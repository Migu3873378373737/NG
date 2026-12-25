# `?=` nao funciona para CC porque o make ja define CC=cc por padrao.
# `:=` garante clang por padrao; `make CC=gcc` continua sobrescrevendo.
CC := clang
# -O2 no desenvolvimento; releases menores podem usar OPT_LEVEL=-Os LTO=-flto.
OPT_LEVEL ?= -O2
LTO ?=
CFLAGS = -D_GNU_SOURCE -Wall -Wextra -std=c11 $(OPT_LEVEL) $(LTO) -Iinclude \
         -MMD -MP \
         -ffunction-sections -fdata-sections \
         -fno-asynchronous-unwind-tables -fno-unwind-tables
LDFLAGS = -lm -lpthread -lz $(LTO) -Wl,--gc-sections -Wl,-s -ldl

OPENSSL_INC ?= /data/data/com.termux/files/usr/include
OPENSSL_LIB ?= /data/data/com.termux/files/usr/lib

# Detecção automatica do OpenSSL para HTTPS nativo (opcional)
ifeq ($(shell test -f $(OPENSSL_INC)/openssl/ssl.h && echo yes),yes)
    CFLAGS += -DNG_HAS_OPENSSL -I$(OPENSSL_INC)
    LDFLAGS += -L$(OPENSSL_LIB) -lssl -lcrypto
else ifeq ($(shell test -f /usr/include/openssl/ssl.h && echo yes),yes)
    CFLAGS += -DNG_HAS_OPENSSL
    LDFLAGS += -lssl -lcrypto
endif

# libcurl e usado pelo cliente HTTP nativo (tambem pelo Independencia)
CURL_INC ?= /data/data/com.termux/files/usr/include
CURL_LIB ?= /data/data/com.termux/files/usr/lib
ifeq ($(shell test -f $(CURL_INC)/curl/curl.h && echo yes),yes)
    CFLAGS += -I$(CURL_INC)
    LDFLAGS += -L$(CURL_LIB) -lcurl
else ifeq ($(shell test -f /usr/include/curl/curl.h && echo yes),yes)
    LDFLAGS += -lcurl
else
    CFLAGS += -DNG_NO_CURL
endif

# libsodium (opcional): usada pelo @wacore para XEdDSA/Curve25519 sign.
SODIUM_INC ?= /data/data/com.termux/files/usr/include
SODIUM_LIB ?= /data/data/com.termux/files/usr/lib
ifeq ($(shell test -f $(SODIUM_INC)/sodium.h && echo yes),yes)
    CFLAGS += -DNG_HAS_SODIUM -I$(SODIUM_INC)
    LDFLAGS += -L$(SODIUM_LIB) -lsodium
else ifeq ($(shell test -f /usr/include/sodium.h && echo yes),yes)
    CFLAGS += -DNG_HAS_SODIUM
    LDFLAGS += -lsodium
endif

# SQLite nativo (opcional: sem ele o modulo @sqlite reporta indisponibilidade)
SQLITE_INC ?= /data/data/com.termux/files/usr/include
SQLITE_LIB ?= /data/data/com.termux/files/usr/lib
ifeq ($(shell test -f $(SQLITE_INC)/sqlite3.h && echo yes),yes)
    CFLAGS += -I$(SQLITE_INC)
    LDFLAGS += -L$(SQLITE_LIB) -lsqlite3
else ifeq ($(shell test -f /usr/include/sqlite3.h && echo yes),yes)
    LDFLAGS += -lsqlite3
else
    CFLAGS += -DNG_NO_SQLITE
endif

# X11 (opcional): backend de janela do Nexus Core (NG-Graphics).
# Sem X11 compilado, o backend headless "null" (sempre presente) continua
# funcionando; nenhuma plataforma fica sem renderizador de CPU.
X11_INC ?= /data/data/com.termux/files/usr/include
X11_LIB ?= /data/data/com.termux/files/usr/lib
ifeq ($(shell test -f $(X11_INC)/X11/Xlib.h && echo yes),yes)
    CFLAGS += -DNG_HAS_X11 -I$(X11_INC)
    LDFLAGS += -L$(X11_LIB) -lX11
else ifeq ($(shell test -f /usr/include/X11/Xlib.h && echo yes),yes)
    CFLAGS += -DNG_HAS_X11
    LDFLAGS += -lX11
endif

SRC = src/main.c src/lexer.c src/parser.c src/ast.c src/runtime.c src/value.c src/interpreter.c src/ng_bytecode.c src/module.c src/ng_native_module.c src/ng_json.c src/ng_http.c src/ng_http_client.c src/ng_net_libs.c src/ng_transpiler_lua.c src/ng_stdlib.c src/ng_n3cache.c src/repl.c src/ng_process.c src/ng_dependency.c src/ng_interop.c src/ng_collection.c src/ng_sqlite.c src/ng_print.c src/ng_dynamicv.c src/ng_l2.c src/ng_ir.c src/ng_lua_optimizer.c src/ng_outbuf.c src/ng_jit.c src/ng_qr.c src/ng_cripto.c src/ng_ws.c src/ng_zap.c src/ng_wacore.c src/ng_graphics_module.c src/ng_audio.c src/nexus/ng_nexus_core.c src/nexus/ng_nexus_render.c src/nexus/ng_nexus_event.c src/nexus/ng_nexus_image.c src/nexus/ng_nexus_texture.c src/nexus/ng_nexus_backend.c src/nexus/ng_nexus_window_null.c src/nexus/ng_nexus_window_x11.c src/nexus/ng_nexus_window_win32.c src/nexus/ng_nexus_font_data.c src/nexus/ng_nexus_3d.c src/nexus/ng_nexus_gpu_gles.c src/nexus/ng_nexus_gpu_vulkan.c src/nexus/ng_nexus_gpu_d3d10.c src/nexus/ng_nexus_window_term.c src/ng_social.c
BINDIR = bin
TARGET = $(BINDIR)/ng
OBJDIR = build
OBJ = $(patsubst %.c,$(OBJDIR)/%.o,$(SRC))
DEP = $(OBJ:.o=.d)
# Em Android/Termux o /storage costuma ser noexec: os testes rodam uma copia
# executavel em $PREFIX/tmp (ou /tmp fora do Termux).
TMPRUN ?= $(if $(PREFIX),$(PREFIX)/tmp/ng-run,/tmp/ng-run)

# Deteccao automatica do Lua embedded (Core 1 do Dynamic V) via API C.
# Termux: /data/data/com.termux/files/usr/include/lua5.4; Linux: /usr/include/lua.h
LUA_INC ?= /data/data/com.termux/files/usr/include
LUA_LIB ?= /data/data/com.termux/files/usr/lib
ifneq ($(wildcard $(LUA_INC)/lua5.4/lua.h),)
    CFLAGS += -DNG_HAS_EMBEDDED_LUA -I$(LUA_INC)/lua5.4
    LDFLAGS += -L$(LUA_LIB) -llua5.4 -Wl,-rpath,$(LUA_LIB)
else ifneq ($(wildcard $(LUA_INC)/lua5.1/lua.h),)
    CFLAGS += -DNG_HAS_EMBEDDED_LUA -I$(LUA_INC)/lua5.1
    LDFLAGS += -L$(LUA_LIB) -llua5.1 -Wl,-rpath,$(LUA_LIB)
else ifneq ($(wildcard $(LUA_INC)/lua.h),)
    CFLAGS += -DNG_HAS_EMBEDDED_LUA -I$(LUA_INC)
    LDFLAGS += -L$(LUA_LIB) -llua -Wl,-rpath,$(LUA_LIB)
else ifneq ($(wildcard /usr/include/lua.h),)
    CFLAGS += -DNG_HAS_EMBEDDED_LUA
    LDFLAGS += -llua
else
    $(info [Makefile] Lua embedded nao detectado: Dynamic V rodara no modo C (fallback Core 0))
endif

all: $(TARGET)

$(TARGET): $(OBJ)
	@mkdir -p $(BINDIR)
	$(CC) $(OBJ) -o $(TARGET) $(LDFLAGS)
	@echo "Build completo: bin/ng gerado com sucesso."
	@chmod +x $(TARGET)

$(OBJDIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

-include $(DEP)

$(TMPRUN): $(TARGET)
	@mkdir -p $(dir $(TMPRUN))
	@cp $(TARGET) $(TMPRUN) && chmod +x $(TMPRUN)

clean:
	rm -rf $(OBJDIR)
	rm -f $(TARGET)
	# preserva $(BINDIR)/windows (build Windows via Makefile.windows)

test: $(TMPRUN)
	@echo "== Executando Testes NG =="
	@$(TMPRUN) executar testes/01_ola_mundo.ng
	@$(TMPRUN) executar testes/02_variaveis.ng
	@$(TMPRUN) executar testes/03_g_y.ng
	@$(TMPRUN) executar testes/04_condicoes.ng
	@$(TMPRUN) executar testes/05_funcoes.ng
	@$(TMPRUN) executar testes/06_json.ng
	@$(TMPRUN) executar testes/07_http_servidor.ng
	@$(TMPRUN) executar testes/08_http_cliente.ng
	@$(TMPRUN) executar testes/09_http_express.ng
	@$(TMPRUN) executar testes/16_loop_um.ng
	@$(TMPRUN) executar testes/17_loop_cinco.ng
	@$(TMPRUN) executar testes/18_loop_muitos.ng
	@$(TMPRUN) executar testes/19_lista_vazia.ng
	@$(TMPRUN) executar testes/20_loop_acentos.ng
	@$(TMPRUN) executar testes/21_print_lista.ng
	@$(TMPRUN) executar testes/22_loop_aninhado.ng
	@$(TMPRUN) executar testes/25_sqlite_basico.ng
	@$(TMPRUN) executar testes/26_sqlite_avancado.ng
	@$(TMPRUN) executar testes/27_sqlite_parametros.ng
	@$(TMPRUN) executar testes/29_json_basico.ng
	@$(TMPRUN) executar testes/30_print_avancado.ng
	@$(TMPRUN) executar testes/31_info_diag.ng
	@$(TMPRUN) executar testes/32_correcoes.ng
	@$(TMPRUN) executar testes/34_oop_lua.ng
	@$(TMPRUN) testes/01_ola_mundo.ng
	@$(TMPRUN) exe testes/01_ola_mundo.ng
	@echo "== Todos os testes concluidos com sucesso! =="

test-loop: $(TMPRUN)
	@bash testes/test_loop.sh $(TMPRUN)

test-sqlite: $(TMPRUN)
	@bash testes/test_sqlite.sh $(TMPRUN)

test-json: $(TMPRUN)
	@bash testes/test_json.sh $(TMPRUN)

test-print: $(TMPRUN)
	@bash testes/test_print.sh $(TMPRUN)

test-audio: $(TMPRUN)
	@bash testes/test_audio.sh $(TMPRUN)

test-cli: $(TMPRUN)
	@bash testes/test_cli.sh $(TMPRUN)

test-graphics: $(TMPRUN)
	@bash testes/test_graphics.sh $(TMPRUN)

test-graphics-3d: $(TMPRUN)
	@bash testes/test_graphics_3d.sh $(TMPRUN)

test-opengl-raster: $(TMPRUN)
	@bash testes/test_opengl_raster.sh $(TMPRUN)

test-vulkan-raster: $(TMPRUN)
	@bash testes/test_vulkan_raster.sh $(TMPRUN)

test-d3d10-raster: $(TMPRUN)
	@bash testes/test_d3d10_raster.sh $(TMPRUN)

test-raster: test-opengl-raster test-vulkan-raster test-d3d10-raster

test-render-harness: $(TMPRUN)
	@NG_RENDERERS="cpu opengl vulkan d3d10" bash testes/test_render_harness.sh $(TMPRUN)

test-cobrinha: $(TMPRUN)
	@bash testes/test_cobrinha.sh $(TMPRUN)

test-editor: $(TMPRUN)
	@bash testes/test_editor.sh $(TMPRUN)

test-jit: $(TMPRUN)
	@bash testes/test_jit.sh $(TMPRUN)

test-jit-termux: $(TMPRUN)
	@bash testes/test_jit_termux.sh $(TMPRUN)

test-all: test-loop test-sqlite test-json test-print test-audio test-cli test-graphics test-graphics-3d test-raster test-cobrinha test-editor

bench: $(TMPRUN)
	@$(TMPRUN) executar testes/bench_long.ng
