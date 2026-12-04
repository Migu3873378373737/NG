#include "ng_bytecode.h"
#include "ng_error.h"
#include "ng_lexer.h"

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
            if (!bc_compile_expr(comp, node->as.binary_expr.left)) return false;
            if (!bc_compile_expr(comp, node->as.binary_expr.right)) return false;
            return bc_emit(comp, op, 0, 0) >= 0;
        }

        default:
            /* Chamadas, arrays, indices, tabelas e funcoes: fallback p/ AST. */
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
            if (!bc_compile_expr(comp, node->as.assign_stmt.value)) return false;
            int32_t idx = bc_name_const(comp, node->as.assign_stmt.name);
            if (idx < 0) return false;
            return bc_emit_name(comp, OP_STORE_VAR, idx,
                                node->as.assign_stmt.name) >= 0;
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

        default:
            /* Loop, funcoes, imports, tabelas, G, etc.: fallback p/ AST. */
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

NGValue ng_bytecode_run(NGInterpreter* interp, NGBytecodeChunk* chunk) {
    if (!interp || !chunk) return ng_val_null();

    NGValue stack[BC_STACK_MAX];
    size_t sp = 0;
    size_t pc = 0;
    bool ok = true;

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
            case OP_CALL:
            case OP_RETURN:
                /* Reservados. O compilador atual nunca os emite. */
                ok = false;
                goto done;
            default:
                ok = false;
                goto done;
        }
    }

done:
    while (sp > 0) ng_val_free(&stack[--sp]);
    (void)ok;
    return ng_val_null();
}
