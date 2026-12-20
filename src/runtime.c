#include "ng_runtime.h"
#include <stdlib.h>
#include <string.h>

NGTable* ng_table_new(size_t initial_size) {
    NGTable* t = (NGTable*)malloc(sizeof(NGTable));
    if (!t) return NULL;
    t->size = initial_size > 0 ? initial_size : 16;
    t->count = 0;
    t->ref_count = 1;
    t->metatable = NULL;
    t->buckets = (NGEntry**)calloc(t->size, sizeof(NGEntry*));
    if (!t->buckets) {
        free(t);
        return NULL;
    }
    return t;
}

void ng_table_free(NGTable* table) {
    ng_table_release(table);
}

void ng_table_retain(NGTable* table) {
    if (table) table->ref_count++;
}

void ng_table_release(NGTable* table) {
    if (!table || table->ref_count == 0) return;
    if (table->ref_count > 1) {
        table->ref_count--;
        return;
    }
    /* Marca como destruida antes de liberar os campos, protegendo contra
       ciclos acidentais (tabela contendo a si mesma). */
    table->ref_count = 0;
    /* Metatabela: zera o campo antes de liberar para que uma metatabela
       apontando para a propria tabela nao entre em recursao (refcount 0). */
    if (table->metatable) {
        NGTable* mt = table->metatable;
        table->metatable = NULL;
        ng_table_release(mt);
    }
    for (size_t i = 0; i < table->size; i++) {
        NGEntry* entry = table->buckets[i];
        while (entry) {
            NGEntry* next = entry->next;
            free(entry->key);
            ng_val_free(&entry->value);
            free(entry);
            entry = next;
        }
    }
    free(table->buckets);
    free(table);
}

/* ------------------------------------------------------------------ */
/* Metatabelas (estilo Lua)                                            */
/* ------------------------------------------------------------------ */

void ng_table_set_metatable(NGTable* table, NGTable* metatable) {
    if (!table) return;
    if (table->metatable == metatable) return;
    ng_table_retain(metatable);           /* aceita NULL */
    NGTable* antiga = table->metatable;
    table->metatable = metatable;
    ng_table_release(antiga);
}

/* Acesso de campo com heranca:
     t.campo -> t.campo
                senao metatable(t).__index.campo
                senao metatable(metatable(t).__index).__index.campo ...
   Somente __index em forma de tabela (o caso classico de OOP). Limite de
   profundidade evita laco infinito em cadeias ciclicas. */
bool ng_table_get_meta(NGTable* table, const char* key, NGValue* out_val) {
    NGTable* atual = table;
    for (int prof = 0; atual && prof < 100; prof++) {
        if (ng_table_get(atual, key, out_val)) return true;
        if (!atual->metatable) return false;
        NGValue indice;
        if (!ng_table_get(atual->metatable, "__index", &indice)) return false;
        if (indice.type != NG_VAL_TABLE || !indice.as.table) return false;
        atual = indice.as.table;
    }
    return false;
}

/* Atribuicao de campo com __newindex (forma de tabela): se a chave nao
   existe e a metatabela define __newindex, escreve na tabela indicada. */
bool ng_table_set_meta(NGTable* table, const char* key, NGValue value) {
    NGTable* atual = table;
    for (int prof = 0; atual && prof < 100; prof++) {
        if (!atual->metatable || ng_table_get(atual, key, NULL)) {
            return ng_table_set(atual, key, value);
        }
        NGValue indice;
        if (!ng_table_get(atual->metatable, "__newindex", &indice)) {
            return ng_table_set(atual, key, value);
        }
        if (indice.type != NG_VAL_TABLE || !indice.as.table) {
            return ng_table_set(atual, key, value);
        }
        atual = indice.as.table;
    }
    ng_val_free(&value);   /* nao ha destino valido: descarta o valor */
    return false;
}
