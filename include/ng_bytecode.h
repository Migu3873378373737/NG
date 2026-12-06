#ifndef NG_BYTECODE_H
#define NG_BYTECODE_H

#include "ng_interpreter.h"
#include <stdint.h>
#include <stddef.h>

/*
 * Interpretador de Bytecode NG (experimental, nao-destrutivo).
 *
 * O bytecode e o caminho padrao (NG_USE_BYTECODE=0 forca a AST). O
 * compilador suporta um subconjunto conservador (Print, Y, atribuicao, Se,
 * Enquanto, literais, variaveis e aritmetica/comparacao). Qualquer no nao
 * suportado faz o compilador retornar NULL e o interpretador volta
 * silenciosamente para a AST.
 */

typedef enum NG_OpCode {
    OP_PUSH_CONST = 0,  /* arg = indice no pool de constantes */
    OP_PUSH_VAR,        /* arg = indice da constante string com o nome */
    OP_STORE_VAR,       /* arg = indice da constante string com o nome */
    OP_PUSH_Y,          /* empilha o registrador semantico Y */
    OP_STORE_Y,         /* desempilha e grava em Y */
    OP_ADD,
    OP_SUB,
    OP_MUL,
    OP_DIV,
    OP_MOD,
    OP_EQ,
    OP_NEQ,
    OP_LT,
    OP_LTE,
    OP_GT,
    OP_GTE,
    OP_JUMP,            /* arg = destino absoluto (indice de instrucao) */
    OP_JUMP_IF_FALSE,   /* arg = destino absoluto; desempilha a condicao */
    OP_CALL,            /* reservado (MVP ainda nao emite) */
    OP_RETURN,          /* reservado (MVP ainda nao emite) */
    OP_PRINT,           /* desempilha e imprime */
    OP_POP,             /* descarta o topo */
    OP_HALT,
    /* --- Extensoes de cobertura + otimizacao --- */
    OP_IMPORT,          /* arg = const string modulo; ng_module_load_into_env */
    OP_ARRAY,           /* arg = n; desempilha n, empilha array NG */
    OP_INDEX,           /* desempilha indice+alvo, empilha elemento */
    OP_TABLE_GET,       /* arg = const string campo; membro de tabela */
    OP_MEMBER_CALL,     /* arg = const string campo; aux = argc; receiver+args -> resultado */
    OP_LOOP_BEGIN,      /* arg = const string var; arg2=end patch (aux); pop iteravel */
    OP_LOOP_END,        /* arg = body target; aux = end; iteracao/retorno */
    OP_INC_VAR,         /* arg = const nome; var = var + 1 (numero) */
    OP_ADD_VAR_VAR      /* arg=dest, aux=srcA, hash=srcB (const idx); X = A + B numerico */
} NG_OpCode;

typedef struct NGInstruction {
    uint8_t op;   /* NG_OpCode */
    int32_t arg;  /* operando principal */
    int32_t aux;  /* operando auxiliar (reservado) */
    /* Inline cache de variavel (usado por PUSH_VAR/STORE_VAR). */
    unsigned long hash;
    void* cache_entry;
    void* cache_interp;
    unsigned long long cache_epoch;
} NGInstruction;

typedef struct NGBytecodeChunk {
    NGInstruction* code;
    size_t count;
    size_t capacity;
    NGValue* constants;
    size_t const_count;
    size_t const_capacity;
} NGBytecodeChunk;

/* Compila a AST para bytecode. Retorna NULL se encontrar algo nao suportado. */
NGBytecodeChunk* ng_compile_ast_to_bytecode(NGAstNode* ast);

/* Executa o chunk. Retorna o valor resultante (atualmente null). */
NGValue ng_bytecode_run(NGInterpreter* interp, NGBytecodeChunk* chunk);

/* Libera codigo e pool de constantes. Aceita NULL. */
void ng_bytecode_chunk_free(NGBytecodeChunk* chunk);

#endif /* NG_BYTECODE_H */
