/*
 * UART.c
 *
 * Created: 21/05/2026 01:21:17 p. m.
 * Author: alexm
 */ 

#include "uart.h"

/*
 * Configura el protocolo serial (UART).
 */
void uart_inicializar(uint16_t ubrr) {
	// Parte el valor del Baud Rate en dos registros de 8 bits
	UBRR0H = (uint8_t)(ubrr >> 8);
	UBRR0L = (uint8_t)ubrr;
	
	// Activa los canales de transmisión (TX) y recepción (RX)
	UCSR0B = (1 << TXEN0) | (1 << RXEN0);
	
	// Configura el modo de datos, 8 bits de datos, 1 bit de parada
	UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);
}

/*
 * Envia un solo carácter por la terminal.
 */
void uart_escribir_caracter(char c) {
	// Espera bloqueando el codigo hasta que el buffer de salida este libre 
	while (!(UCSR0A & (1 << UDRE0)));
	UDR0 = c; // Hace el envio
}

/*
 * Envía un texto completo.
 */
void uart_escribir_cadena(const char *cadena) {
	// Recorre y envaa cada letra hasta topar con el fin del texto ('\0')
	while (*cadena != '\0') {
		uart_escribir_caracter(*cadena);
		cadena++;
	}
}

/*
 * Convierte un numero de 8 bits (0-255) a texto visible en consola
 */
void uart_escribir_uint8(uint8_t valor) {
	// Las divisiones y modulos separan centenas, decenas y unidades.
	// Agregar '0' es el truco para convertir el digito numerico en texto ASCII.
	if (valor >= 100) {
		uart_escribir_caracter((valor / 100) + '0');
		uart_escribir_caracter(((valor / 10) % 10) + '0');
		uart_escribir_caracter((valor % 10) + '0');
	} else if (valor >= 10) {
		uart_escribir_caracter((valor / 10) + '0');
		uart_escribir_caracter((valor % 10) + '0');
	} else {
		uart_escribir_caracter(valor + '0');
	}
}

/*
 * Revisa si el usuario presiono una tecla
 */
uint8_t uart_disponible(void) {
	// Retorna 1 si hay un dato sin leer en el buffer 
	return (UCSR0A & (1 << RXC0));
}

/*
 * Lee un caracter escrito por el usuario
 */
char uart_leer_caracter(void) {
	// Espera hasta que llegue un dato
	while (!(UCSR0A & (1 << RXC0)));
	return UDR0; // Extrae y retorna el dato del buffer
}