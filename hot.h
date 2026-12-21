#pragma once
// Piazza la funzione in RAM (sezione .time_critical di arduino-pico/pico-sdk):
// niente cache miss XIP sulla flash nei percorsi caldi.
//
// HOT        : funzioni normali definite nei .cpp (simbolo forte, una sola definizione).
// HOT_INL(n) : funzioni inline definite DENTRO la classe (COMDAT). OGNI funzione deve avere un nome
//              di sezione UNIVOCO (n): se piu funzioni condividono la stessa sezione COMDAT, il linker
//              tiene il gruppo di un solo file e scarta gli altri, perdendo funzioni (la chiamata viene
//              risolta a zero e il programma impazzisce). Stessa tecnica di __not_in_flash_func() del pico-sdk.
#define HOT          __attribute__((section(".time_critical.pi64")))
#define HOT_INL(n)   __attribute__((section(".time_critical.pi64i." #n)))
