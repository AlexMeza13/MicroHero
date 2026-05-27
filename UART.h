/*
 * UART.h
 *
 * Created: 21/05/2026 01:21:30 p. m.
 *  Author: alexm
 */ 

#ifndef UART_H_
#define UART_H_

#include <avr/io.h>
#include <stdint.h>

//Definicion de nuestras funciones
void uart_inicializar(uint16_t ubrr);
void uart_escribir_caracter(char c);
void uart_escribir_cadena(const char *cadena);
void uart_escribir_uint8(uint8_t valor);
uint8_t uart_disponible(void);
char uart_leer_caracter(void);

#endif