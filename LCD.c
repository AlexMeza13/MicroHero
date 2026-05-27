/*
 * LCD.c
 *
 * Created: 21/05/2026 01:19:36 p. m.
 * Author: alexm
 */ 

#include "LCD.h"

/*
 * Enviamos 4 bits (un nibble) a la pantalla LCD.
 * Como los pines de datos (D4-D7) estan distribuidos entre el PORTB y el PORTC y no están en orden, se limpian y asignan bit por bit.
 */
static void lcd_send_nibble(uint8_t nibble) {
	// Limpiar los pines de datos especificos
	PORTB &= ~((1 << PB2) | (1 << PB5));
	PORTC &= ~((1 << PC0) | (1 << PC1));

	// Asignar los bits cruzando los puertos en base a nuestra conexion 
	if (nibble & 0x01) PORTB |= (1 << PB2); // D4
	if (nibble & 0x02) PORTB |= (1 << PB5); // D5
	if (nibble & 0x04) PORTC |= (1 << PC0); // D6
	if (nibble & 0x08) PORTC |= (1 << PC1); // D7

	// Pulso de Enable
	PORTB |= (1 << PB3);
	_delay_us(5);
	PORTB &= ~(1 << PB3);
	_delay_us(100);
}

/*
 * Envia un byte completo (8 bits)
 */
static void lcd_send(uint8_t valor, uint8_t rs) {
	if (rs) PORTB |= (1 << PB4);  // Modo Dato (RS = 1)
	else    PORTB &= ~(1 << PB4); // Modo Comando (RS = 0)
	
	lcd_send_nibble(valor >> 4);  // Envia los 4 bits mas significativos
	lcd_send_nibble(valor & 0x0F); // Envia los 4 bits menos significativos
	_delay_ms(2);
}

/*
 * Configura los puertos de salida y ejecuta la secuencia de arranque de el controlador en modo de 4 bits.
 */
void lcd_init(void) {
	DDRB |= (1 << PB2) | (1 << PB3) | (1 << PB4) | (1 << PB5);
	DDRC |= (1 << PC0) | (1 << PC1);
	PORTB &= ~((1 << PB4) | (1 << PB3));
	
	_delay_ms(150);
	
	PORTB &= ~(1 << PB4);
	lcd_send_nibble(0x03); _delay_ms(5);
	lcd_send_nibble(0x03); _delay_us(150);
	lcd_send_nibble(0x03); _delay_us(150);
	lcd_send_nibble(0x02); _delay_ms(2); 
	
	lcd_send(0x28, 0); 
	lcd_send(0x0C, 0); 
	lcd_send(0x01, 0); 
	_delay_ms(10);
	lcd_send(0x06, 0); 
}

// Funciones de envio de instrucciones o letras sueltas
void lcd_send_command(uint8_t cmd) { 
	lcd_send(cmd, 0); 
}

void lcd_write_character(uint8_t ch) { 
	lcd_send(ch, 1); 
}

/*
 * Recorre una cadena de texto e imprime letra por letra 
 */
void lcd_write_word(uint8_t w[]) {
	for(int i=0; w[i]!='\0'; i++) lcd_write_character(w[i]);
}

/*
 * Limpia la pantalla.
 */
void lcd_clear(void) {
	lcd_send_command(0x01);
	_delay_ms(50); //Delay largo porque toma tiempo borrar 
}

/*
 * Mueve el cursor a unas coordenadas específicas (Fila Y, Columna X).
 */
void lcd_goto_xy(uint8_t y, uint8_t x) {
	// Direcciones de memoria en un LCD 20x4
	uint8_t address[] = {0x80, 0xC0, 0x94, 0xD4}; // 0x94 y 0xD4 son para 20x4
	
	// Limita las coordenadas para evitar escribir fuera de la pantalla
	if (x > 19) x = 19;
	if (y > 3) y = 3;
	
	// Suma la columna actual a la direccion base de la fila
	lcd_send_command(address[y] + x);
}