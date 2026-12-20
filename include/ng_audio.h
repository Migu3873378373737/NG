#ifndef NG_AUDIO_H
#define NG_AUDIO_H

/*
 * ng_audio.h - modulo nativo @audio da NG.
 *
 * Exposto na linguagem como a tabela global `Audio` apos
 * `Importar @audio` (aliases: @som, @sound).
 */

/* Registra o modulo nos carregadores nativos (chamado por
   ng_native_modules_init). */
void ng_audio_module_register(void);

#endif /* NG_AUDIO_H */
