#ifndef NG_RUNTIME_H
#define NG_RUNTIME_H

#include "ng_value.h"
#include <stdio.h>

typedef struct NGEntry {
    char* key;
    NGValue value;
    struct NGEntry* next;
} NGEntry;

typedef struct NGTable {
    NGEntry** buckets;
    size_t size;
    size_t count;
    /* Compartilhamento seguro: valores de tabela sao referencias. */
    size_t ref_count;
    /* Metatabela (estilo Lua): __index, __newindex, __call. Referencia
       contada; ciclos (ex.: Pessoa.__index = Pessoa) nao sao coletados
       porque o runtime usa refcount, nao GC. */
    struct NGTable* metatable;
} NGTable;

typedef struct NGEnv {
    NGTable table;
    struct NGEnv* parent;
} NGEnv;

NGTable* ng_table_new(size_t initial_size);
void ng_table_free(NGTable* table);

/* Implementacoes dos metodos quentes como 'static inline' nos headers (C11):
   eliminam overhead de chamada cross-TU no interpretador (build sem LTO). */

static inline unsigned long ng_hash_str(const char* str) {
    unsigned long hash = 1469598103934665603UL;
    while (*str) {
        hash ^= (unsigned char)(*str++);
        hash *= 1099511628211UL;
    }
    return hash;
}

static const char* const g_small_index_keys[10] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9"
};

void ng_table_retain(struct NGTable* table);
void ng_table_release(struct NGTable* table);

/* Metatabela e acesso com heranca (implementado em runtime.c; nao inline
   porque a busca por __index e recursiva por cadeia de tabelas). */
void ng_table_set_metatable(NGTable* table, NGTable* metatable);
bool ng_table_get_meta(NGTable* table, const char* key, NGValue* out_val);
bool ng_table_set_meta(NGTable* table, const char* key, NGValue value);

static inline bool ng_table_set_ex(NGTable* restrict table, const char* key, unsigned long prehash,
                                   NGValue value, NGEntry** out_entry, bool* created) {
    if (!table || !key) return false;
    if (table->size == 0 || !table->buckets) return false;
    unsigned long h = prehash % table->size;
    NGEntry* entry = table->buckets[h];
    while (entry) {
        if (strcmp(entry->key, key) == 0) {
            ng_val_free(&entry->value);
            entry->value = value;
            if (out_entry) *out_entry = entry;
            if (created) *created = false;
            return true;
        }
        entry = entry->next;
    }
    NGEntry* new_entry = (NGEntry*)malloc(sizeof(NGEntry));
    if (!new_entry) return false;
    new_entry->key = strdup(key);
    if (!new_entry->key) {
        free(new_entry);
        return false;
    }
    new_entry->value = value;
    new_entry->next = table->buckets[h];
    table->buckets[h] = new_entry;
    table->count++;
    if (out_entry) *out_entry = new_entry;
    if (created) *created = true;
    return true;
}

static inline bool ng_table_set(NGTable* restrict table, const char* key, NGValue value) {
    if (!table || !key) return false;
    return ng_table_set_ex(table, key, ng_hash_str(key), value, NULL, NULL);
}

static inline bool ng_table_get(NGTable* restrict table, const char* key, NGValue* out_val) {
    if (!table || !key) return false;
    unsigned long h = ng_hash_str(key) % table->size;
    NGEntry* entry = table->buckets[h];
    while (entry) {
        if (strcmp(entry->key, key) == 0) {
            if (out_val) *out_val = entry->value;
            return true;
        }
        entry = entry->next;
    }
    return false;
}

static inline bool ng_table_unset(NGTable* restrict table, const char* key) {
    if (!table || !key) return false;
    unsigned long h = ng_hash_str(key) % table->size;
    NGEntry** link = &table->buckets[h];
    while (*link) {
        NGEntry* entry = *link;
        if (strcmp(entry->key, key) == 0) {
            *link = entry->next;
            free(entry->key);
            ng_val_free(&entry->value);
            free(entry);
            table->count--;
            return true;
        }
        link = &entry->next;
    }
    return false;
}

/* Devolve a chave canonica de um indice. Para 0..9 usa literais estaticos,
   evitando snprintf/alocacao em loops densos; fora desse intervalo formata
   em buf (que pertence ao chamador). */
static inline const char* ng_index_key(long long index, char* buf, size_t buf_size) {
    if (index >= 0 && index < 10) {
        return g_small_index_keys[index];
    }
    snprintf(buf, buf_size, "%lld", index);
    return buf;
}

static inline NGEnv* ng_env_new(NGEnv* parent) {
    NGEnv* env = (NGEnv*)malloc(sizeof(NGEnv));
    if (!env) return NULL;
    /* Evita alocar um NGTable separado so para copi-lo para dentro do env. */
    env->table.size = 16;
    env->table.count = 0;
    env->table.ref_count = 1;
    env->table.metatable = NULL;
    env->table.buckets = (NGEntry**)calloc(env->table.size, sizeof(NGEntry*));
    if (!env->table.buckets) {
        free(env);
        return NULL;
    }
    env->parent = parent;
    return env;
}

static inline void ng_env_free(NGEnv* env) {
    if (!env) return;
    for (size_t i = 0; i < env->table.size; i++) {
        NGEntry* entry = env->table.buckets[i];
        while (entry) {
            NGEntry* next = entry->next;
            free(entry->key);
            ng_val_free(&entry->value);
            free(entry);
            entry = next;
        }
    }
    free(env->table.buckets);
    free(env);
}

static inline bool ng_env_set(NGEnv* env, const char* key, NGValue value) {
    if (!env) return false;
    return ng_table_set(&env->table, key, value);
}

/* Igual a ng_env_set, mas informa se a variavel foi criada (estrutura mudou)
   e devolve o NGEntry resultante (para o inline cache). */
static inline bool ng_env_set_ex(NGEnv* env, const char* key, NGValue value,
                                 NGEntry** out_entry, bool* created) {
    if (!env) return false;
    return ng_table_set_ex(&env->table, key, ng_hash_str(key), value, out_entry, created);
}

/* Procura um NGEntry na cadeia de escopos usando hash ja calculado.
   Usado pelos inline caches do interpretador. */
static inline NGEntry* ng_env_find_hashed(NGEnv* env, const char* key, unsigned long prehash) {
    for (NGEnv* scope = env; scope; scope = scope->parent) {
        if (scope->table.size == 0 || !scope->table.buckets) continue;
        unsigned long h = prehash % scope->table.size;
        for (NGEntry* entry = scope->table.buckets[h]; entry; entry = entry->next) {
            if (entry->key == key || strcmp(entry->key, key) == 0) return entry;
        }
    }
    return NULL;
}

/* Retorna true se a variavel foi CRIADA (estrutura mudou). */
static inline bool ng_env_assign(NGEnv* env, const char* key, NGValue value) {
    if (!env || !key) {
        ng_val_free(&value);
        return false;
    }
    /* Uma unica passagem pela cadeia de escopos: no acerto substitui direto,
       evitando duplo hash/strcmp de ng_env_has + ng_env_set. */
    unsigned long prehash = ng_hash_str(key);
    for (NGEnv* scope = env; scope; scope = scope->parent) {
        if (scope->table.size == 0 || !scope->table.buckets) continue;
        unsigned long h = prehash % scope->table.size;
        for (NGEntry* entry = scope->table.buckets[h]; entry; entry = entry->next) {
            if (strcmp(entry->key, key) == 0) {
                ng_val_free(&entry->value);
                entry->value = value;
                return false;
            }
        }
    }
    bool created = false;
    ng_table_set_ex(&env->table, key, prehash, value, NULL, &created);
    return created;
}

static inline bool ng_env_get(NGEnv* env, const char* key, NGValue* out_val) {
    NGEnv* curr = env;
    while (curr) {
        if (ng_table_get(&curr->table, key, out_val)) {
            return true;
        }
        curr = curr->parent;
    }
    return false;
}

static inline bool ng_env_unset(NGEnv* env, const char* key) {
    if (!env || !key) return false;
    unsigned long h = ng_hash_str(key) % env->table.size;
    NGEntry** link = &env->table.buckets[h];
    while (*link) {
        NGEntry* entry = *link;
        if (strcmp(entry->key, key) == 0) {
            *link = entry->next;
            free(entry->key);
            ng_val_free(&entry->value);
            free(entry);
            env->table.count--;
            return true;
        }
        link = &entry->next;
    }
    return false;
}

#endif // NG_RUNTIME_H
