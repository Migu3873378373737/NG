#ifndef NG_INTERPRETER_H
#define NG_INTERPRETER_H

#include "ng_ast.h"
#include "ng_runtime.h"

struct NGBytecodeChunk; /* include/ng_bytecode.h (evita dependencia circular) */

typedef struct NGInterpreter {
    NGEnv* globals;
    NGEnv* current_env;
    NGValue reg_y; // Registrador semântico especial 'Y'
    const char* current_file;
    bool is_subinterpreter;
    struct NGTable* receiver_table; // Tabela receptora do metodo atual
    bool diag_enabled; // Cache do flag NG_DIAG (evita getenv por operacao em loops)
    unsigned long long env_epoch; // Muda quando a estrutura de escopos muda.
    bool use_bytecode;            // padrao: true; NG_USE_BYTECODE=0 forca AST
    struct NGBytecodeChunk* bc_chunk; // cache do bytecode compilado (1x)
} NGInterpreter;

void ng_interp_init(NGInterpreter* interp, const char* filename, bool is_subinterpreter);
void ng_interp_cleanup(NGInterpreter* interp);
bool ng_interp_run(NGInterpreter* interp, NGAstNode* program);
bool ng_interp_run_jit(NGInterpreter* interp, NGAstNode* program);
NGValue ng_interp_call_func(NGInterpreter* interp, const NGValue* func, NGValue* args, size_t arg_count);

#endif // NG_INTERPRETER_H
