
#ifndef KEYBOARD_H
#define KEYBOARD_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

	// Intenta leer un código del teclado.
	bool keyboard_read_scancode(uint8_t* scancode);

	// Convierte un scancode en un carácter.
	char keyboard_scancode_to_char(uint8_t scancode);

	// Procesa el scancode y guarda el carácter en el búfer.
	void keyboard_process_scancode(uint8_t scancode);

	// Obtiene un carácter del búfer.
	bool keyboard_getchar(char* character);

#ifdef __cplusplus
}
#endif

#endif
