#include "ng_bytecode.h"
#include "ng_error.h"
#include "ng_lexer.h"
#include "ng_module.h"
#include "ng_collection.h"
#include "ng_runtime.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* =========================================================================
 * Compilador AST -> Bytecode
 * ========================================================================= */

typedef struct NGBytecodeCompiler {
    NGBytecodeChunk* chunk;
    bool failed;
} NGBytecodeCompiler;

static int32_t bc_add_const(NGBytecodeChunk* c, NGValue value) {
    if (!c) return -1;
    if (c->const_count >= c->const_capacity) {
        size_t cap = c->const_capacity ? c->const_capacity * 2 : 16;
        NGValue* grown = (NGValue*)realloc(c->constants, cap * sizeof(NGValue));
        if (!grown) return -1;
        c->constants = grown;
        c->const_capacity = cap;
    }
    int32_t index = (int32_t)c->const_count;
    c->constants[c->const_count++] = value;
    return index;
}

static int64_t bc_emit(NGBytecodeCompiler* comp, NG_OpCode op, int32_t arg, int32_t aux) {
    if (!comp || comp->failed) return -1;
    NGBytecodeChunk* c = comp->chunk;
    if (c->count >= c->capacity) {
        size_t cap = c->capacity ? c->capacity * 2 : 64;
        NGInstruction* grown = (NGInstruction*)realloc(c->code, cap * sizeof(NGInstruction));
        if (!grown) {
            comp->failed = true;
            return -1;
        }
        c->code = grown;
        c->capacity = cap;
    }
    int64_t index = (int64_t)c->count;
    c->code[c->count].op = (uint8_t)op;
    c->code[c->count].arg = arg;
    c->code[c->count].aux = aux;
    c->code[c->count].hash = 0;
    c->code[c->count].cache_entry = NULL;
    c->code[c->count].cache_interp = NULL;
    c->code[c->count].cache_epoch = 0;
    c->count++;
    return index;
}

/* Emite PUSH_VAR/STORE_VAR com hash do nome ja calculado para o inline cache. */
static int64_t bc_emit_name(NGBytecodeCompiler* comp, NG_OpCode op,
                            int32_t name_index, const char* name) {
    int64_t at = bc_emit(comp, op, name_index, 0);
    if (at >= 0 && name) comp->chunk->code[at].hash = ng_hash_str(name);
    return at;
}

static void bc_patch(NGBytecodeChunk* c, int64_t at, int32_t target) {
    if (!c || at < 0 || (size_t)at >= c->count) return;
    c->code[at].arg = target;
}

static int32_t bc_name_const(NGBytecodeCompiler* comp, const char* name) {
    if (!name) {
        comp->failed = true;
        return -1;
    }
    int32_t idx = bc_add_const(comp->chunk, ng_val_string(name));
    if (idx < 0) comp->failed = true;
    return idx;
}

static NG_OpCode bc_binary_op(int token) {
    switch (token) {
        case NG_TOK_PLUS:    return OP_ADD;
        case NG_TOK_MINUS:   return OP_SUB;
        case NG_TOK_STAR:    return OP_MUL;
        case NG_TOK_SLASH:   return OP_DIV;
        case NG_TOK_PERCENT: return OP_MOD;
        case NG_TOK_EQ:      return OP_EQ;
        case NG_TOK_NEQ:     return OP_NEQ;
        case NG_TOK_LT:      return OP_LT;
        case NG_TOK_LTE:     return OP_LTE;
        case NG_TOK_GT:      return OP_GT;
        case NG_TOK_GTE:     return OP_GTE;
        default:             return (NG_OpCode)-1;
    }
}

static bool bc_compile_expr(NGBytecodeCompiler* comp, NGAstNode* node);
static bool bc_compile_stmt(NGBytecodeCompiler* comp, NGAstNode* node);

static bool bc_compile_expr(NGBytecodeCompiler* comp, NGAstNode* node) {
    if (!comp || comp->failed) return false;
    if (!node) {
        comp->failed = true;
        return false;
    }

    switch (node->type) {
        case NG_AST_EXPR_LITERAL: {
            int32_t idx = bc_add_const(comp->chunk,
                                       ng_val_clone(&node->as.literal_expr.value));
            if (idx < 0) {
                comp->failed = true;
                return false;
            }
            return bc_emit(comp, OP_PUSH_CONST, idx, 0) >= 0;
        }

        case NG_AST_EXPR_IDENTIFIER: {
            const char* name = node->as.id_expr.name;
            if (name && name[0] == 'Y' && name[1] == '\0') {
                return bc_emit(comp, OP_PUSH_Y, 0, 0) >= 0;
            }
            int32_t idx = bc_name_const(comp, name);
            if (idx < 0) return false;
            return bc_emit_name(comp, OP_PUSH_VAR, idx, name) >= 0;
        }

        case NG_AST_EXPR_BINARY: {
            NG_OpCode op = bc_binary_op(node->as.binary_expr.op);
            if ((int)op < 0) {
                comp->failed = true;
                return false;
            }
            NGAstNode* ln = node->as.binary_expr.left;
            NGAstNode* rn = node->as.binary_expr.right;
            /* constant folding: literal op literal */
            if (ln && rn && ln->type == NG_AST_EXPR_LITERAL && rn->type == NG_AST_EXPR_LITERAL) {
                const NGValue* lv = &ln->as.literal_expr.value;
                const NGValue* rv = &rn->as.literal_expr.value;
                bool folded = false;
                NGValue c = ng_val_null();
                if (lv->type == NG_VAL_NUMBER && rv->type == NG_VAL_NUMBER) {
                    double a = lv->as.number, b = rv->as.number, r = 0.0;
                    bool is_num = true;
                    switch (op) {
                        case OP_ADD: r = a + b; break;
                        case OP_SUB: r = a - b; break;
                        case OP_MUL: r = a * b; break;
                        case OP_DIV: r = (b == 0.0 ? 0.0 : a / b); break;
                        case OP_MOD: r = (b == 0.0 ? 0.0 : fmod(a, b)); break;
                        default: is_num = false; break;
                    }
                    if (is_num) { c = ng_val_number(r); folded = true; }
                    else {
                        bool rb = false; bool is_bool = true;
                        switch (op) {
                            case OP_EQ:  rb = a == b; break;
                            case OP_NEQ: rb = a != b; break;
                            case OP_LT:  rb = a < b; break;
                            case OP_LTE: rb = a <= b; break;
                            case OP_GT:  rb = a > b; break;
                            case OP_GTE: rb = a >= b; break;
                            default: is_bool = false; break;
                        }
                        if (is_bool) { c = ng_val_bool(rb); folded = true; }
                    }
                } else if (op == OP_ADD && lv->type == NG_VAL_STRING && rv->type == NG_VAL_STRING) {
                    const char* a = lv->as.string ? lv->as.string : "";
                    const char* b = rv->as.string ? rv->as.string : "";
                    size_t la = strlen(a), lb = strlen(b);
                    char* s = (char*)malloc(la + lb + 1);
                    if (s) {
                        memcpy(s, a, la);
                        memcpy(s + la, b, lb + 1);
                        c = ng_val_string_take(s);
                        folded = true;
                    }
                }
                if (folded) {
                    int32_t idx = bc_add_const(comp->chunk, c);
                    if (idx < 0) { comp->failed = true; return false; }
                    return bc_emit(comp, OP_PUSH_CONST, idx, 0) >= 0;
                }
            }
            if (!bc_compile_expr(comp, ln)) return false;
            if (!bc_compile_expr(comp, rn)) return false;
            return bc_emit(comp, op, 0, 0) >= 0;
        }

        case NG_AST_EXPR_ARRAY: {
            size_t count = node->as.array_expr.count;
            for (size_t i = 0; i < count; i++) {
                if (!bc_compile_expr(comp, node->as.array_expr.elements[i])) return false;
            }
            return bc_emit(comp, OP_ARRAY, (int32_t)count, 0) >= 0;
        }

        case NG_AST_EXPR_INDEX: {
            if (!bc_compile_expr(comp, node->as.index_expr.target)) return false;
            if (!bc_compile_expr(comp, node->as.index_expr.index)) return false;
            return bc_emit(comp, OP_INDEX, 0, 0) >= 0;
        }

        case NG_AST_EXPR_TABLE_GET: {
            if (!bc_compile_expr(comp, node->as.table_get.table)) return false;
            int32_t fidx = bc_name_const(comp, node->as.table_get.field);
            if (fidx < 0) return false;
            return bc_emit(comp, OP_TABLE_GET, fidx, 0) >= 0;
        }

        case NG_AST_EXPR_CALL: {
            NGAstNode* callee = node->as.call_expr.callee;
            size_t arg_count = node->as.call_expr.arg_count;
            bool member_call = callee && callee->type == NG_AST_EXPR_TABLE_GET;

            if (member_call) {
                /* avalia receptor uma unica vez; preserva receiver_table */
                if (!bc_compile_expr(comp, callee->as.table_get.table)) return false;
            } else {
                if (!bc_compile_expr(comp, callee)) return false;
            }

            /* receiver precisa ficar abaixo dos args: reordena empilhando args depois */
            for (size_t i = 0; i < arg_count; i++) {
                if (!bc_compile_expr(comp, node->as.call_expr.args[i])) return false;
            }

            if (member_call) {
                int32_t fidx = bc_name_const(comp, callee->as.table_get.field);
                if (fidx < 0) return false;
                return bc_emit(comp, OP_MEMBER_CALL, fidx, (int32_t)arg_count) >= 0;
            }
            return bc_emit(comp, OP_CALL, (int32_t)arg_count, 0) >= 0;
        }

        default:
            /* Funcoes, tabelas, etc.: fallback p/ AST. */
            comp->failed = true;
            return false;
    }
}

static bool bc_compile_stmt(NGBytecodeCompiler* comp, NGAstNode* node) {
    if (!comp || comp->failed) return false;
    if (!node) return true;

    switch (node->type) {
        case NG_AST_PROGRAM: {
            for (size_t i = 0; i < node->as.program.count; i++) {
                if (!bc_compile_stmt(comp, node->as.program.statements[i])) return false;
            }
            return true;
        }

        case NG_AST_STMT_PRINT: {
            if (!bc_compile_expr(comp, node->as.print_stmt.expr)) return false;
            return bc_emit(comp, OP_PRINT, 0, 0) >= 0;
        }

        case NG_AST_STMT_Y: {
            if (!bc_compile_expr(comp, node->as.y_stmt.expr)) return false;
            return bc_emit(comp, OP_STORE_Y, 0, 0) >= 0;
        }

        case NG_AST_STMT_ASSIGN: {
            const char* aname = node->as.assign_stmt.name;
            NGAstNode* val = node->as.assign_stmt.value;
            /* peephole: X = X + 1  ->  OP_INC_VAR X */
            if (aname && val && val->type == NG_AST_EXPR_BINARY &&
                val->as.binary_expr.op == NG_TOK_PLUS &&
                val->as.binary_expr.left &&
                val->as.binary_expr.left->type == NG_AST_EXPR_IDENTIFIER &&
                val->as.binary_expr.left->as.id_expr.name &&
                strcmp(val->as.binary_expr.left->as.id_expr.name, aname) == 0 &&
                val->as.binary_expr.right &&
                val->as.binary_expr.right->type == NG_AST_EXPR_LITERAL &&
                val->as.binary_expr.right->as.literal_expr.value.type == NG_VAL_NUMBER &&
                val->as.binary_expr.right->as.literal_expr.value.as.number == 1.0) {
                int32_t idx = bc_name_const(comp, aname);
                if (idx < 0) return false;
                return bc_emit_name(comp, OP_INC_VAR, idx, aname) >= 0;
            }
            /* peephole: X = A + B (numerico) -> OP_ADD_VAR_VAR */
            if (aname && val && val->type == NG_AST_EXPR_BINARY &&
                val->as.binary_expr.op == NG_TOK_PLUS &&
                val->as.binary_expr.left && val->as.binary_expr.left->type == NG_AST_EXPR_IDENTIFIER &&
                val->as.binary_expr.left->as.id_expr.name &&
                val->as.binary_expr.right && val->as.binary_expr.right->type == NG_AST_EXPR_IDENTIFIER &&
                val->as.binary_expr.right->as.id_expr.name) {
                int32_t didx = bc_name_const(comp, aname);
                int32_t aidx = bc_name_const(comp, val->as.binary_expr.left->as.id_expr.name);
                int32_t bidx = bc_name_const(comp, val->as.binary_expr.right->as.id_expr.name);
                if (didx < 0 || aidx < 0 || bidx < 0) { comp->failed = true; return false; }
                int64_t at = bc_emit(comp, OP_ADD_VAR_VAR, didx, aidx);
                if (at < 0) return false;
                comp->chunk->code[at].hash = (unsigned long)bidx;   /* srcB const idx */
                return true;
            }
            if (!bc_compile_expr(comp, val)) return false;
            int32_t idx = bc_name_const(comp, aname);
            if (idx < 0) return false;
            return bc_emit_name(comp, OP_STORE_VAR, idx, aname) >= 0;
        }

        case NG_AST_STMT_IF: {
            if (!bc_compile_expr(comp, node->as.if_stmt.condition)) return false;
            int64_t jfalse = bc_emit(comp, OP_JUMP_IF_FALSE, 0, 0);
            if (jfalse < 0) return false;

            if (!bc_compile_stmt(comp, node->as.if_stmt.then_block)) return false;

            bool has_else = node->as.if_stmt.else_block != NULL;
            int64_t jend = -1;
            if (has_else) {
                jend = bc_emit(comp, OP_JUMP, 0, 0);
                if (jend < 0) return false;
            }

            bc_patch(comp->chunk, jfalse, (int32_t)comp->chunk->count);

            if (has_else) {
                if (!bc_compile_stmt(comp, node->as.if_stmt.else_block)) return false;
                bc_patch(comp->chunk, jend, (int32_t)comp->chunk->count);
            }
            return true;
        }

        case NG_AST_STMT_WHILE: {
            int32_t loop_start = (int32_t)comp->chunk->count;
            if (!bc_compile_expr(comp, node->as.while_stmt.condition)) return false;
            int64_t jfalse = bc_emit(comp, OP_JUMP_IF_FALSE, 0, 0);
            if (jfalse < 0) return false;

            if (!bc_compile_stmt(comp, node->as.while_stmt.block)) return false;
            if (bc_emit(comp, OP_JUMP, loop_start, 0) < 0) return false;

            bc_patch(comp->chunk, jfalse, (int32_t)comp->chunk->count);
            return true;
        }

        case NG_AST_STMT_IMPORT: {
            int32_t midx = bc_name_const(comp, node->as.import_stmt.module_name);
            if (midx < 0) return false;
            return bc_emit(comp, OP_IMPORT, midx, 0) >= 0;
        }

        case NG_AST_STMT_LOOP: {
            /* Loop var in iteravel [ body ]
               OP_LOOP_BEGIN var ; body ; OP_LOOP_END body_start end */
            int32_t vidx = bc_name_const(comp, node->as.loop_stmt.var_name);
            if (vidx < 0) return false;

            if (!bc_compile_expr(comp, node->as.loop_stmt.iterable)) return false;

            int64_t begin = bc_emit(comp, OP_LOOP_BEGIN, vidx, 0);
            if (begin < 0) return false;

            int32_t body_start = (int32_t)comp->chunk->count;
            if (!bc_compile_stmt(comp, node->as.loop_stmt.body)) return false;

            int64_t end = bc_emit(comp, OP_LOOP_END, body_start, 0);
            if (end < 0) return false;

            /* OP_LOOP_BEGIN.aux -> fim; OP_LOOP_END.aux -> fim */
            comp->chunk->code[begin].aux = (int32_t)comp->chunk->count;
            comp->chunk->code[end].aux = (int32_t)comp->chunk->count;
            return true;
        }

        default:
            /* Funcoes, tabelas, G, etc.: fallback p/ AST. */
            comp->failed = true;
            return false;
    }
}

NGBytecodeChunk* ng_compile_ast_to_bytecode(NGAstNode* ast) {
    if (!ast) return NULL;

    NGBytecodeChunk* chunk = (NGBytecodeChunk*)calloc(1, sizeof(NGBytecodeChunk));
    if (!chunk) return NULL;

    NGBytecodeCompiler comp;
    comp.chunk = chunk;
    comp.failed = false;

    if (!bc_compile_stmt(&comp, ast)) {
        ng_bytecode_chunk_free(chunk);
        return NULL;
    }
    if (bc_emit(&comp, OP_HALT, 0, 0) < 0) {
        ng_bytecode_chunk_free(chunk);
        return NULL;
    }
    return chunk;
}

void ng_bytecode_chunk_free(NGBytecodeChunk* chunk) {
    if (!chunk) return;
    free(chunk->code);
    if (chunk->constants) {
        for (size_t i = 0; i < chunk->const_count; i++) {
            ng_val_free(&chunk->constants[i]);
        }
        free(chunk->constants);
    }
    free(chunk);
}

/* =========================================================================
 * VM stack-based
 * ========================================================================= */

#define BC_STACK_MAX 256

static bool bc_truthy(const NGValue* value) {
    if (!value) return false;
    switch (value->type) {
        case NG_VAL_NULL:    return false;
        case NG_VAL_BOOL:    return value->as.boolean;
        case NG_VAL_NUMBER:  return value->as.number != 0.0;
        case NG_VAL_STRING:  return value->as.string && value->as.string[0] != '\0';
        case NG_VAL_TABLE:   return value->as.table && value->as.table->count > 0;
        case NG_VAL_FUNCTION:
        case NG_VAL_NATIVE_FUNC:
            return true;
    }
    return false;
}

static NGValue bc_concat(const NGValue* l, const NGValue* r) {
    size_t l_len = strlen(l->as.string ? l->as.string : "");
    size_t r_len = strlen(r->as.string ? r->as.string : "");
    char* concat = (char*)malloc(l_len + r_len + 1);
    if (!concat) return ng_val_null();
    memcpy(concat, l->as.string ? l->as.string : "", l_len);
    memcpy(concat + l_len, r->as.string ? r->as.string : "", r_len + 1);
    return ng_val_string_take(concat);
}

static NGValue bc_binary(NG_OpCode op, NGValue* l, NGValue* r) {
    NGValue res = ng_val_null();

    if (l->type == NG_VAL_NUMBER && r->type == NG_VAL_NUMBER) {
        double a = l->as.number;
        double b = r->as.number;
        switch (op) {
            case OP_ADD: res = ng_val_number(a + b); break;
            case OP_SUB: res = ng_val_number(a - b); break;
            case OP_MUL: res = ng_val_number(a * b); break;
            case OP_DIV: res = ng_val_number(b == 0.0 ? 0.0 : a / b); break;
            case OP_MOD: res = ng_val_number(b == 0.0 ? 0.0 : fmod(a, b)); break;
            case OP_EQ:  res = ng_val_bool(a == b); break;
            case OP_NEQ: res = ng_val_bool(a != b); break;
            case OP_LT:  res = ng_val_bool(a < b); break;
            case OP_LTE: res = ng_val_bool(a <= b); break;
            case OP_GT:  res = ng_val_bool(a > b); break;
            case OP_GTE: res = ng_val_bool(a >= b); break;
            default: break;
        }
    } else if (l->type == NG_VAL_STRING && r->type == NG_VAL_STRING &&
               op == OP_ADD) {
        res = bc_concat(l, r);
    } else if (op == OP_EQ) {
        if (l->type == NG_VAL_NULL && r->type == NG_VAL_NULL) {
            res = ng_val_bool(true);
        } else if (l->type == NG_VAL_BOOL && r->type == NG_VAL_BOOL) {
            res = ng_val_bool(l->as.boolean == r->as.boolean);
        } else if (l->type == NG_VAL_STRING && r->type == NG_VAL_STRING) {
            res = ng_val_bool(strcmp(l->as.string ? l->as.string : "",
                                     r->as.string ? r->as.string : "") == 0);
        } else if (l->type == NG_VAL_TABLE && r->type == NG_VAL_TABLE) {
            res = ng_val_bool(l->as.table == r->as.table);   /* identidade, como no Lua */
        } else {
            res = ng_val_bool(false);
        }
    } else if (op == OP_NEQ) {
        if (l->type == NG_VAL_NULL && r->type == NG_VAL_NULL) {
            res = ng_val_bool(false);
        } else if (l->type == NG_VAL_BOOL && r->type == NG_VAL_BOOL) {
            res = ng_val_bool(l->as.boolean != r->as.boolean);
        } else if (l->type == NG_VAL_STRING && r->type == NG_VAL_STRING) {
            res = ng_val_bool(strcmp(l->as.string ? l->as.string : "",
                                     r->as.string ? r->as.string : "") != 0);
        } else if (l->type == NG_VAL_TABLE && r->type == NG_VAL_TABLE) {
            res = ng_val_bool(l->as.table != r->as.table);
        } else {
            res = ng_val_bool(true);
        }
    }
    return res;
}

static inline bool bc_cache_hit(const NGInstruction* ins, NGInterpreter* interp) {
    return ins->cache_entry && ins->cache_interp == (void*)interp &&
           ins->cache_epoch == interp->env_epoch;
}

#define BC_LOOP_MAX 64

typedef struct BCLoopFrame {
    NGValue collection;  /* owned */
    size_t length;
    size_t index;        /* proximo a processar (1-based ja setou 0) */
    char* var_name;      /* owned */
    NGValue saved_value; /* owned */
    bool had_previous;
} BCLoopFrame;

static bool bc_is_array(const NGValue* v) {
    if (!v || v->type != NG_VAL_TABLE || !v->as.table) return false;
    NGValue flag;
    return ng_table_get(v->as.table, "_is_array", &flag) &&
           flag.type == NG_VAL_BOOL && flag.as.boolean;
}

/* Igual a NG_AST_EXPR_INDEX. */
static NGValue bc_index_get(const NGValue* target, const NGValue* index) {
    NGValue result = ng_val_null();
    if (target->type == NG_VAL_TABLE && target->as.table) {
        if (index->type == NG_VAL_NUMBER) {
            char key[32];
            NGValue field;
            if (ng_table_get(target->as.table,
                             ng_index_key((long long)index->as.number, key, sizeof(key)),
                             &field)) {
                result = ng_val_clone(&field);
            }
        } else if (index->type == NG_VAL_STRING && index->as.string) {
            NGValue field;
            if (ng_table_get_meta(target->as.table, index->as.string, &field)) {
                result = ng_val_clone(&field);
            }
        }
    } else if (target->type == NG_VAL_STRING && target->as.string &&
               index->type == NG_VAL_NUMBER) {
        long long idx = (long long)index->as.number;
        size_t len = strlen(target->as.string);
        if (idx >= 0 && (size_t)idx < len) {
            char ch[2] = { target->as.string[idx], '\0' };
            result = ng_val_string(ch);
        }
    }
    return result;
}

/* Seta var_name = elemento i do array; invalida caches se criou. */
static void bc_loop_set_var(NGInterpreter* interp, BCLoopFrame* f, size_t i) {
    char key[32];
    NGValue item = ng_val_null();
    if (!ng_table_get(f->collection.as.table, ng_index_key((long long)i, key, sizeof(key)), &item)) {
        item = ng_val_null();
    }
    bool created = false;
    ng_env_set_ex(interp->current_env, f->var_name, ng_val_clone(&item), NULL, &created);
    if (created) interp->env_epoch++;
}

static void bc_loop_restore(NGInterpreter* interp, BCLoopFrame* f) {
    if (f->had_previous) {
        ng_env_set(interp->current_env, f->var_name, f->saved_value);
        f->saved_value = ng_val_null();
        interp->env_epoch++;
    } else {
        ng_env_unset(interp->current_env, f->var_name);
        interp->env_epoch++;
    }
}

/* Chamada de funcao: nativa, NG ou tabela chamavel. */
static NGValue bc_call(NGInterpreter* interp, const NGValue* callee,
                       NGValue* args, size_t arg_count) {
    NGValue result = ng_val_null();
    bool called = false;
    NGTable* prev_receiver = interp->receiver_table;

    if (callee->type == NG_VAL_TABLE && callee->as.table) {
        NGValue call_method;
        bool achou = ng_table_get(callee->as.table, "__call", &call_method) ||
                     ng_table_get(callee->as.table, "novo", &call_method) ||
                     ng_table_get(callee->as.table, "Novo", &call_method);
        bool prepend_self = false;
        if (!achou && callee->as.table->metatable &&
            ng_table_get(callee->as.table->metatable, "__call", &call_method)) {
            achou = true;
            prepend_self = true;
        }
        if (achou) {
            interp->receiver_table = callee->as.table;
            if (prepend_self) {
                NGValue* tmp = (NGValue*)malloc(sizeof(NGValue) * (arg_count + 1));
                if (tmp) {
                    tmp[0] = ng_val_clone(callee);
                    for (size_t k = 0; k < arg_count; k++) tmp[k + 1] = ng_val_clone(&args[k]);
                    result = ng_interp_call_func(interp, &call_method, tmp, arg_count + 1);
                    for (size_t k = 0; k < arg_count + 1; k++) ng_val_free(&tmp[k]);
                    free(tmp);
                } else {
                    result = ng_interp_call_func(interp, &call_method, args, arg_count);
                }
            } else {
                result = ng_interp_call_func(interp, &call_method, args, arg_count);
            }
            called = true;
        }
    }
    if (!called && (callee->type == NG_VAL_NATIVE_FUNC || callee->type == NG_VAL_FUNCTION)) {
        result = ng_interp_call_func(interp, callee, args, arg_count);
        called = true;
    }
    if (!called) {
        ng_error_print(NG_ERR_UNDEFINED_FUNC, "Funcao Nao Encontrada",
                       interp->current_file, 0, 0,
                       "Tentativa de chamar um identificador que nao e uma funcao valida.",
                       "Verifique o nome da funcao.");
    }
    interp->receiver_table = prev_receiver;
    return result;
}

NGValue ng_bytecode_run(NGInterpreter* interp, NGBytecodeChunk* chunk) {
    if (!interp || !chunk) return ng_val_null();

    NGValue stack[BC_STACK_MAX];
    size_t sp = 0;
    size_t pc = 0;
    bool ok = true;

    BCLoopFrame lstack[BC_LOOP_MAX];
    size_t lsp = 0;

    while (pc < chunk->count) {
        NGInstruction* ins = &chunk->code[pc++];

        switch ((NG_OpCode)ins->op) {
            case OP_PUSH_CONST: {
                if (sp >= BC_STACK_MAX || ins->arg < 0 ||
                    (size_t)ins->arg >= chunk->const_count) { ok = false; goto done; }
                stack[sp++] = ng_val_clone(&chunk->constants[ins->arg]);
                break;
            }
            case OP_PUSH_VAR: {
                if (sp >= BC_STACK_MAX) { ok = false; goto done; }
                const char* name = chunk->constants[ins->arg].as.string;
                if (bc_cache_hit(ins, interp)) {
                    stack[sp++] = ng_val_clone(&((NGEntry*)ins->cache_entry)->value);
                    break;
                }
                NGEntry* e = ng_env_find_hashed(interp->current_env, name, ins->hash);
                if (e) {
                    ins->cache_entry = e;
                    ins->cache_interp = interp;
                    ins->cache_epoch = interp->env_epoch;
                    stack[sp++] = ng_val_clone(&e->value);
                } else {
                    ng_error_print(NG_ERR_UNDEFINED_VAR, "Variavel Nao Definida",
                                   interp->current_file, 0, 0,
                                   "A variavel referenciada nao foi declarada anteriormente.",
                                   "Certifique-se de atribuir um valor antes do uso.");
                    stack[sp++] = ng_val_null();
                }
                break;
            }
            case OP_STORE_VAR: {
                if (sp == 0) { ok = false; goto done; }
                NGValue v = stack[--sp];
                const char* name = chunk->constants[ins->arg].as.string;
                if (bc_cache_hit(ins, interp)) {
                    NGEntry* e = (NGEntry*)ins->cache_entry;
                    ng_val_free(&e->value);
                    e->value = v;
                    break;
                }
                NGEntry* e = ng_env_find_hashed(interp->current_env, name, ins->hash);
                if (e) {
                    ng_val_free(&e->value);
                    e->value = v;
                } else {
                    bool created = false;
                    NGEntry* ne = NULL;
                    ng_env_set_ex(interp->current_env, name, v, &ne, &created);
                    if (created) interp->env_epoch++;
                    e = ne;
                }
                ins->cache_entry = e;
                ins->cache_interp = interp;
                ins->cache_epoch = interp->env_epoch;
                break;
            }
            case OP_PUSH_Y: {
                if (sp >= BC_STACK_MAX) { ok = false; goto done; }
                stack[sp++] = ng_val_clone(&interp->reg_y);
                break;
            }
            case OP_STORE_Y: {
                if (sp == 0) { ok = false; goto done; }
                NGValue v = stack[--sp];
                ng_val_free(&interp->reg_y);
                interp->reg_y = v;
                break;
            }
            case OP_ADD:
            case OP_SUB:
            case OP_MUL:
            case OP_DIV:
            case OP_MOD:
            case OP_EQ:
            case OP_NEQ:
            case OP_LT:
            case OP_LTE:
            case OP_GT:
            case OP_GTE: {
                if (sp < 2) { ok = false; goto done; }
                NGValue r = stack[--sp];
                NGValue l = stack[--sp];
                NGValue res = bc_binary((NG_OpCode)ins->op, &l, &r);
                ng_val_free(&l);
                ng_val_free(&r);
                stack[sp++] = res;
                break;
            }
            case OP_INC_VAR: {
                const char* name = chunk->constants[ins->arg].as.string;
                NGEntry* e = NULL;
                if (bc_cache_hit(ins, interp)) {
                    e = (NGEntry*)ins->cache_entry;
                } else {
                    e = ng_env_find_hashed(interp->current_env, name, ins->hash);
                }
                if (e && e->value.type == NG_VAL_NUMBER) {
                    e->value.as.number += 1.0;
                    ins->cache_entry = e;
                    ins->cache_interp = interp;
                    ins->cache_epoch = interp->env_epoch;
                } else if (e) {
                    NGValue one = ng_val_number(1.0);
                    NGValue res = bc_binary(OP_ADD, &e->value, &one);
                    ng_val_free(&e->value);
                    e->value = res;
                    ins->cache_entry = e;
                    ins->cache_interp = interp;
                    ins->cache_epoch = interp->env_epoch;
                } else {
                    bool created = false;
                    ng_env_set_ex(interp->current_env, name, ng_val_number(1.0), &e, &created);
                    if (created) interp->env_epoch++;
                    ins->cache_entry = e;
                    ins->cache_interp = interp;
                    ins->cache_epoch = interp->env_epoch;
                }
                break;
            }
            case OP_ADD_VAR_VAR: {
                int32_t didx = ins->arg, aidx = ins->aux, bidx = (int32_t)ins->hash;
                if (didx < 0 || aidx < 0 || bidx < 0 ||
                    (size_t)didx >= chunk->const_count || (size_t)aidx >= chunk->const_count ||
                    (size_t)bidx >= chunk->const_count) break;
                const char* dname = chunk->constants[didx].as.string;
                const char* aname = chunk->constants[aidx].as.string;
                const char* bname = chunk->constants[bidx].as.string;
                NGEntry* ed = ng_env_find_hashed(interp->current_env, dname, ng_hash_str(dname));
                NGEntry* ea = ng_env_find_hashed(interp->current_env, aname, ng_hash_str(aname));
                NGEntry* eb = ng_env_find_hashed(interp->current_env, bname, ng_hash_str(bname));
                if (ea && eb && ea->value.type == NG_VAL_NUMBER && eb->value.type == NG_VAL_NUMBER) {
                    double r = ea->value.as.number + eb->value.as.number;
                    if (ed) { ng_val_free(&ed->value); ed->value = ng_val_number(r); }
                    else { bool created=false; ng_env_set_ex(interp->current_env, dname, ng_val_number(r), &ed, &created); if (created) interp->env_epoch++; }
                }
                break;
            }
            case OP_JUMP:
                pc = (size_t)ins->arg;
                break;
            case OP_JUMP_IF_FALSE: {
                if (sp == 0) { ok = false; goto done; }
                NGValue cond = stack[--sp];
                bool is_true = bc_truthy(&cond);
                ng_val_free(&cond);
                if (!is_true) pc = (size_t)ins->arg;
                break;
            }
            case OP_PRINT: {
                if (sp == 0) { ok = false; goto done; }
                NGValue v = stack[--sp];
                ng_val_print(&v);
                ng_val_free(&v);
                break;
            }
            case OP_POP: {
                if (sp == 0) { ok = false; goto done; }
                ng_val_free(&stack[--sp]);
                break;
            }
            case OP_HALT:
                goto done;

            case OP_IMPORT: {
                const char* mod = chunk->constants[ins->arg].as.string;
                (void)ng_module_load_into_env(mod, interp);
                interp->env_epoch++;
                break;
            }

            case OP_ARRAY: {
                int32_t n = ins->arg;
                if (n < 0 || sp < (size_t)n) { ok = false; goto done; }
                NGTable* array = ng_table_new(n > 0 ? (size_t)n : 8);
                ng_table_set(array, "_is_array", ng_val_bool(true));
                /* elementos empilhados em ordem; popped reverso */
                NGValue* elems = (NGValue*)malloc(sizeof(NGValue) * (n > 0 ? (size_t)n : 1));
                if (!elems) { ok = false; goto done; }
                for (int32_t k = n - 1; k >= 0; k--) {
                    elems[k] = stack[--sp];   /* transfere propriedade */
                }
                for (int32_t k = 0; k < n; k++) {
                    char key[32];
                    ng_table_set(array, ng_index_key(k, key, sizeof(key)), elems[k]);
                }
                free(elems);
                ng_table_set(array, "length", ng_val_number((double)n));
                if (sp >= BC_STACK_MAX) { ok = false; goto done; }
                stack[sp++] = ng_val_table(array);
                break;
            }

            case OP_INDEX: {
                if (sp < 2) { ok = false; goto done; }
                NGValue index = stack[--sp];
                NGValue target = stack[--sp];
                NGValue res = bc_index_get(&target, &index);
                ng_val_free(&target);
                ng_val_free(&index);
                stack[sp++] = res;
                break;
            }

            case OP_TABLE_GET: {
                if (sp == 0) { ok = false; goto done; }
                NGValue tbl = stack[--sp];
                NGValue res = ng_val_null();
                const char* field = chunk->constants[ins->arg].as.string;
                if (tbl.type == NG_VAL_TABLE && tbl.as.table) {
                    NGValue fv;
                    if (ng_table_get_meta(tbl.as.table, field, &fv)) res = ng_val_clone(&fv);
                }
                ng_val_free(&tbl);
                stack[sp++] = res;
                break;
            }

            case OP_CALL: {
                int32_t argc = ins->arg;
                if (argc < 0 || sp < (size_t)argc + 1) { ok = false; goto done; }
                NGValue* args = (NGValue*)malloc(sizeof(NGValue) * (argc > 0 ? (size_t)argc : 1));
                if (!args) { ok = false; goto done; }
                for (int32_t k = argc - 1; k >= 0; k--) args[k] = stack[--sp];
                NGValue callee = stack[--sp];
                NGValue res = bc_call(interp, &callee, args, (size_t)argc);
                ng_val_free(&callee);
                for (int32_t k = 0; k < argc; k++) ng_val_free(&args[k]);
                free(args);
                stack[sp++] = res;
                break;
            }

            case OP_MEMBER_CALL: {
                int32_t argc = ins->aux;
                if (argc < 0 || sp < (size_t)argc + 1) { ok = false; goto done; }
                const char* field = chunk->constants[ins->arg].as.string;
                NGValue* args = (NGValue*)malloc(sizeof(NGValue) * (argc > 0 ? (size_t)argc : 1));
                if (!args) { ok = false; goto done; }
                for (int32_t k = argc - 1; k >= 0; k--) args[k] = stack[--sp];
                NGValue receiver = stack[--sp];
                NGValue callee = ng_val_null();
                NGTable* prev_receiver = interp->receiver_table;
                if (receiver.type == NG_VAL_TABLE && receiver.as.table) {
                    interp->receiver_table = receiver.as.table;
                    NGValue fv;
                    if (ng_table_get_meta(receiver.as.table, field, &fv)) callee = ng_val_clone(&fv);
                }
                NGValue res = bc_call(interp, &callee, args, (size_t)argc);
                interp->receiver_table = prev_receiver;
                ng_val_free(&callee);
                ng_val_free(&receiver);
                for (int32_t k = 0; k < argc; k++) ng_val_free(&args[k]);
                free(args);
                stack[sp++] = res;
                break;
            }

            case OP_LOOP_BEGIN: {
                if (sp == 0) { ok = false; goto done; }
                NGValue collection = stack[--sp];
                const char* var_name = chunk->constants[ins->arg].as.string;
                int32_t end = ins->aux;
                if (!bc_is_array(&collection)) {
                    ng_error_print(NG_ERR_TYPE_MISMATCH, "Colecao Invalida no Loop",
                                   interp->current_file, 0, 0,
                                   "O comando 'Loop' espera uma lista/criacao de colecao com '[' e ']'.",
                                   "Use uma lista, por exemplo: Nomes = [\"Ana\", \"Joao\"].");
                    ng_val_free(&collection);
                    pc = (size_t)end;
                    break;
                }
                if (lsp >= BC_LOOP_MAX) { ng_val_free(&collection); ok = false; goto done; }
                BCLoopFrame* f = &lstack[lsp++];
                f->collection = collection;     /* owned */
                f->length = ng_array_length(&collection);
                f->index = 0;
                f->var_name = strdup(var_name);
                NGValue prev = ng_val_null();
                f->had_previous = ng_env_get(interp->current_env, var_name, &prev);
                f->saved_value = f->had_previous ? ng_val_clone(&prev) : ng_val_null();
                if (f->length == 0) {
                    bc_loop_restore(interp, f);
                    ng_val_free(&f->collection);
                    free(f->var_name);
                    ng_val_free(&f->saved_value);
                    lsp--;
                    pc = (size_t)end;
                    break;
                }
                bc_loop_set_var(interp, f, 0);
                break;
            }

            case OP_LOOP_END: {
                if (lsp == 0) { ok = false; goto done; }
                BCLoopFrame* f = &lstack[lsp - 1];
                f->index++;
                if (f->index < f->length) {
                    bc_loop_set_var(interp, f, f->index);
                    pc = (size_t)ins->arg;   /* body_start */
                } else {
                    int32_t end = ins->aux;
                    bc_loop_restore(interp, f);
                    ng_val_free(&f->collection);
                    free(f->var_name);
                    ng_val_free(&f->saved_value);
                    lsp--;
                    pc = (size_t)end;
                }
                break;
            }

            case OP_RETURN:
                /* reservado */
                ok = false;
                goto done;
            default:
                ok = false;
                goto done;
        }
    }

done:
    while (sp > 0) ng_val_free(&stack[--sp]);
    while (lsp > 0) {
        lsp--;
        ng_val_free(&lstack[lsp].collection);
        free(lstack[lsp].var_name);
        ng_val_free(&lstack[lsp].saved_value);
    }
    (void)ok;
    return ng_val_null();
}
