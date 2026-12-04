#include "ng_lexer.h"
#include "ng_parser.h"
#include "ng_interpreter.h"
#include "ng_error.h"
#include "ng_http.h"
#include "ng_n3cache.h"
#include "ng_repl.h"
#include "ng_dependency.h"
#include "ng_net_libs.h"
#include "ng_dynamicv.h"
#include "ng_outbuf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>   /* resolucao de arquivos NG (stat/S_ISREG) */

#ifdef _WIN32
/* setenv/unsetenv/getenv: implementacoes Win32 com semantica de `overwrite`
   (o _putenv_s puro ignorava overwrite=0 e sobrescrevia variaveis do usuario). */
#include "../compat/windows/posix_compat.h"
#endif

/* ============================================================
 * Dynamic V Dual-Core (Invicta):
 *   - Core 0 (C11): executor / runtime nativo e fallback.
 *   - Core 1 (Lua embedded): worker de otimização semântica e IR.
 *   - L2 Barramento: fila de tarefas e sincronização C11.
 *   - N3 Cache: cache persistente de V-units em disco com escrita atômica.
 * ========================================================= */
static NGAstNode* v_prepare_program(const char* filepath, const char* source,
                                   bool store_compiled, bool* out_error) {
    return ng_dynamicv_prepare_program(filepath, source, store_compiled, out_error);
}

static char* read_file(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long size = ftell(f);
    if (size < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    char* buffer = (char*)malloc((size_t)size + 1);
    if (!buffer) {
        fclose(f);
        return NULL;
    }
    size_t read_count = fread(buffer, 1, (size_t)size, f);
    buffer[read_count] = '\0';
    fclose(f);
    return buffer;
}

/* ============================================================
 * Resolucao automatica de arquivos NG (atalho da CLI):
 *   ng prog.ng  ->  ng executar prog.ng
 *   ng prog     ->  ng executar prog.ng  (quando prog.ng existir)
 * ========================================================= */

/* O caminho aponta para um arquivo regular (Linux, Android e Windows). */
static bool arquivo_regular(const char* path) {
    struct stat st;
    if (stat(path, &st) != 0) return false;
    return S_ISREG(st.st_mode) != 0;
}

static bool termina_com_ng(const char* path) {
    size_t n = strlen(path);
    return n > 3 && strcmp(path + n - 3, ".ng") == 0;
}

/*
 * Devolve (string alocada) o programa NG correspondente a `nome`:
 *   "prog.ng" -> "prog.ng", sem checar existencia: o fluxo de execucao
 *               preserva o erro claro de "arquivo nao encontrado";
 *   "prog"    -> "prog.ng" somente se esse arquivo existir, NULL caso contrario.
 * NULL tambem indica falha de memoria.
 */
static char* resolver_arquivo_ng(const char* nome) {
    size_t n = strlen(nome);
    if (termina_com_ng(nome)) {
        char* copia = (char*)malloc(n + 1);
        if (copia) memcpy(copia, nome, n + 1);
        return copia;
    }
    char* candidato = (char*)malloc(n + 4);
    if (!candidato) return NULL;
    memcpy(candidato, nome, n);
    memcpy(candidato + n, ".ng", 4);
    if (arquivo_regular(candidato)) return candidato;
    free(candidato);
    return NULL;
}

/*
 * Reescreve os argumentos como "ng executar <arquivo> [resto...]".
 * O caminho e copiado para o fim do proprio bloco alocado, entao o ponteiro
 * continua valido ate o fim do processo (mesmo esquema do atalho original).
 */
static char** argv_com_executar(int* argc_io, char** argv, const char* arquivo) {
    int argc = *argc_io;
    size_t len = strlen(arquivo);
    size_t cabecalho = sizeof(char*) * (size_t)(argc + 2);
    char** novo = (char**)malloc(cabecalho + len + 1);
    if (!novo) return NULL;
    char* destino = (char*)novo + cabecalho;
    memcpy(destino, arquivo, len + 1);
    novo[0] = argv[0];
    novo[1] = (char*)"executar";
    novo[2] = destino;
    for (int i = 2; i < argc; i++) novo[i + 1] = argv[i];
    novo[argc + 1] = NULL;
    *argc_io = argc + 1;
    return novo;
}

static void print_help(void) {
    printf("NG — Next Generation Language (v4.0)\n");
    printf("Uso: ng [comando] [argumentos]\n\n");
    printf("Sem argumentos, inicia o REPL interativo (digite 'sair' ou Ctrl+D para encerrar).\n");
    printf("Ordem de resolucao: comandos/flags -> arquivos NG -> REPL.\n\n");
    printf("Comandos principais:\n");
    printf("  <arquivo.ng>            Executa o programa (atalho de 'executar <arquivo.ng>')\n");
    printf("  <arquivo>               Procura '<arquivo>.ng' e executa\n");
    printf("  exe <arquivo.ng>        Execucao explicita (alias de 'executar')\n");
    printf("  executar <arquivo.ng>   Executa um programa NG\n");
    printf("    --subinterpreter      Ativa subinterpretador isolado\n");
    printf("    --no-subinterpreter   Desativa subinterpretador (padrao)\n");
    printf("    --backend=lua         Usa o runtime Lua (transpilacao NG->Lua)\n");
    printf("  compilar <arquivo.ng>   Valida sintaxe e prepara cache N3\n");
    printf("  verificar <arquivo.ng>  Verifica sintaxe e integridade\n");
    printf("  limpar-cache            Limpa o cache N3 do projeto\n");
    printf("  dynamicv status         Status do Dynamic V Dual-Core (Core 0/1, L2, estatísticas)\n");
    printf("  dynamicv cache          Inspeção do cache N3\n");
    printf("  dynamicv limpar         Limpa o cache N3 do Dynamic V\n");
    printf("  dynamicv diagnostico    Diagnóstico de ambiente + benchmark miss/hit\n");
    printf("  i <pacote|URL> [-g]     Instala dependencia (alias de 'independencia install')\n");
    printf("  independencia install <pacote|URL> [-g]   Instala dependencia (alias: des i)\n");
    printf("  independencia desinstalar <pacote|URL>    Remove dependencia (alias: des des)\n");
    printf("  independencia list                        Lista dependencias (alias: des list)\n");
    printf("  versao                  Exibe versao do runtime NG\n");
    printf("  ajuda                   Exibe esta mensagem de ajuda\n");
}

int main(int argc, char** argv) {
    if (argc < 2) {
        ng_native_modules_init();
        int rc = ng_repl_run();
        ng_outbuf_flush();
        return rc;
    }

    /* Android/Termux: o JIT (mmap RWX) faz o sistema matar o processo; desliga por padrao.
       Para ligar mesmo assim: NG_JIT_DISABLE=0 ng programa.ng */
#ifdef __ANDROID__
    setenv("NG_JIT_DISABLE", "1", 0);
#endif

    /* Saida imediata: sem isso o Print so aparecia quando o programa terminava,
       e um bot em loop parecia "travado" sem escrever nada. */
    setenv("NG_OUTBUF_DISABLE", "1", 0);
    setvbuf(stdout, NULL, _IOLBF, 0);

    /*
     * Prioridade de resolucao da CLI:
     *   1) comandos especiais e flags (versao, ajuda, executar, i, ...);
     *   2) arquivos NG ("ng prog.ng" ou "ng prog" -> prog.ng);
     *   3) REPL (somente quando chamado sem argumentos, ja tratado acima).
     */
    const char* cmd = argv[1];

    /* Alias de execucao explicita: "ng exe prog.ng" == "ng executar prog.ng". */
    if (strcmp(cmd, "exe") == 0) cmd = "executar";

    if (strcmp(cmd, "versao") == 0 || strcmp(cmd, "--version") == 0 || strcmp(cmd, "-v") == 0) {
        printf("NG Language Engine v4.0 (C11 Native Runtime)\n");
        printf("Plataforma: Linux/Android (Termux compatible)\n");
        return 0;
    }

    if (strcmp(cmd, "ajuda") == 0 || strcmp(cmd, "--help") == 0 || strcmp(cmd, "-h") == 0) {
        print_help();
        return 0;
    }

    if (strcmp(cmd, "limpar-cache") == 0) {
        n3_cache_clean();
        printf("[NG/N3] Cache limpo com sucesso.\n");
        return 0;
    }

    if (strcmp(cmd, "dynamicv") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Uso: ng dynamicv <status|cache|limpar|diagnostico>\n");
            return 1;
        }
        if (strcmp(argv[2], "status") == 0) { ng_dynamicv_status(stdout); return 0; }
        if (strcmp(argv[2], "cache") == 0) { ng_dynamicv_cache_info(stdout); return 0; }
        if (strcmp(argv[2], "limpar") == 0) { ng_dynamicv_clean_cache(); return 0; }
        if (strcmp(argv[2], "diagnostico") == 0) { ng_dynamicv_diagnostico(stdout); return 0; }
        fprintf(stderr, "Subcomando desconhecido: '%s'.\n", argv[2]);
        return 1;
    }

    if (strcmp(cmd, "independência") == 0 || strcmp(cmd, "independencia") == 0 ||
        strcmp(cmd, "des") == 0) {
        if (argc < 3) {
            fprintf(stderr, "[Independência] Subcomando ausente. Digite 'ng ajuda'.\n");
            return 1;
        }
        return ng_dependency_command(argc - 2, argv + 2);
    }

    /* Aliases diretos de instalacao: "ng i <pacote> [-g]" e
       "ng install <pacote> [-g]" equivalem a "ng independencia install ...".
       ng_dependency_command ja aceita "i"/"install" como acao de instalacao. */
    if (strcmp(cmd, "i") == 0 || strcmp(cmd, "install") == 0) {
        return ng_dependency_command(argc - 1, argv + 1);
    }

    /* 2) Arquivos NG: "ng prog.ng" roda direto; "ng prog" procura "prog.ng".
       Um nome que nao e comando nem arquivo NG vira erro aqui. */
    if (strcmp(cmd, "executar") != 0 && strcmp(cmd, "verificar") != 0 &&
        strcmp(cmd, "compilar") != 0) {
        char* alvo = resolver_arquivo_ng(argv[1]);
        if (!alvo) {
            if (termina_com_ng(argv[1])) {
                fprintf(stderr, "Erro: memoria insuficiente para resolver '%s'.\n", argv[1]);
            } else if (argv[1][0] == '-') {
                fprintf(stderr, "Flag desconhecida: '%s'. Digite 'ng ajuda' para opcoes disponiveis.\n",
                        argv[1]);
            } else {
                fprintf(stderr, "Comando desconhecido: '%s' (tambem foi tentado '%s.ng'). "
                                "Digite 'ng ajuda' para opcoes disponiveis.\n", argv[1], argv[1]);
            }
            ng_outbuf_flush();
            return 1;
        }
        char** novo_argv = argv_com_executar(&argc, argv, alvo);
        free(alvo);
        if (!novo_argv) {
            fprintf(stderr, "Erro: memoria insuficiente para processar os argumentos.\n");
            ng_outbuf_flush();
            return 1;
        }
        argv = novo_argv;
        cmd = argv[1];
    }

    /* 3) Execucao: "executar"/"verificar"/"compilar" + atalho de arquivo. */
    if (strcmp(cmd, "executar") == 0 || strcmp(cmd, "verificar") == 0 || strcmp(cmd, "compilar") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Erro: Arquivo '.ng' nao especificado.\n");
            fprintf(stderr, "Uso: ng %s <arquivo.ng>\n", cmd);
            ng_outbuf_flush();
            return 1;
        }

        /* Caminho explicito: se nao existir mas "<caminho>.ng" existir, usa o
           sufixo (mesma regra da forma direta "ng <arquivo>"). */
        if (!termina_com_ng(argv[2]) && !arquivo_regular(argv[2])) {
            char* com_sufo = resolver_arquivo_ng(argv[2]);
            if (com_sufo) argv[2] = com_sufo;   /* valido ate o fim do processo */
        }

        const char* filepath = argv[2];
        bool subinterpreter = false;

        for (int i = 3; i < argc; i++) {
            if (strcmp(argv[i], "--subinterpreter") == 0) {
                subinterpreter = true;
            } else if (strcmp(argv[i], "--no-subinterpreter") == 0) {
                subinterpreter = false;
            }
        }

        char* source = read_file(filepath);
        if (!source) {
            ng_error_print(NG_ERR_FILE_NOT_FOUND, "Arquivo Nao Encontrado", filepath, 0, 0,
                           "Nao foi possivel abrir o arquivo especificado.", "Verifique o caminho do arquivo '.ng'.");
            ng_outbuf_flush();
            return 1;
        }

        /* Backend de execucao: "c" (padrao, fluxo Dynamic V/N3 Cache) ou "lua"
           (runtime externo via transpilacao). */
        const char* backend = "c";
        for (int i = 3; i < argc; i++) {
            if (strncmp(argv[i], "--backend=", 10) == 0) {
                backend = argv[i] + 10;
            }
        }
        const char* backend_env = getenv("NG_BACKEND");
        if (backend_env && backend_env[0]) backend = backend_env;

        /* Backend Lua: bypass do interpretador AST em C11 (transpila -> runtime Lua). */
        if (backend && strcmp(backend, "lua") == 0 && strcmp(cmd, "executar") == 0) {
            NGValue lua_out = ng_net_libs_exec_source(source, "lua", true);
            const char* out_str = (lua_out.type == NG_VAL_STRING) ? lua_out.as.string : NULL;
            if (out_str) fputs(out_str, stdout);
            ng_val_free(&lua_out);
            free(source);
            return 0;
        }

        /* Dynamic V: divisao FASE PREPARACAO (N3 HIT/MISS) -> FASE EXECUCAO. */
        bool v_error = false;
        NGAstNode* program = v_prepare_program(filepath, source,
                                                (strcmp(cmd, "executar") == 0 || strcmp(cmd, "compilar") == 0),
                                                &v_error);

        if (v_error) {
            free(source);
            ng_outbuf_flush();
            return 1;
        }

        if (strcmp(cmd, "verificar") == 0) {
            printf("[NG] Sintaxe verificada com sucesso em '%s'. Nenhum erro encontrado.\n", filepath);
            ng_ast_free(program);
            free(source);
            ng_outbuf_flush();
            return 0;
        }

        if (strcmp(cmd, "compilar") == 0) {
            printf("[NG/N3] AST compilada e cache salvo para '%s'.\n", filepath);
            ng_ast_free(program);
            free(source);
            ng_outbuf_flush();
            return 0;
        }

        // Executar
        ng_native_modules_init();
        NGInterpreter interp;
        ng_interp_init(&interp, filepath, subinterpreter);
        bool success = ng_interp_run_jit(&interp, program);

        ng_interp_cleanup(&interp);
        ng_ast_free(program);
        free(source);
        ng_outbuf_flush();
        return success ? 0 : 1;
    }

    /* Inalcanvel: toda rota acima termina em "executar" (fallback seguro). */
    fprintf(stderr, "Comando desconhecido: '%s'. Digite 'ng ajuda' para opcoes disponiveis.\n", cmd);
    ng_outbuf_flush();
    return 1;
}
