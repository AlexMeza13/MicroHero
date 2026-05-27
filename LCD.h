/*
 * LCD.h
 *
 * Created: 21/05/2026 01:19:23 p. m.
 *  Author: alexm
 */ 

#ifndef LCD_H_
#define LCD_H_

#include <avr/io.h>
#include <util/delay.h>

// Definición de Puertos y Pines según tu README
#define RS_PORT PORTB
#define RS_DDR  DDRB
#define RS_BIT  PB4

#define E_PORT  PORTB
#define E_DDR   DDRB
#define E_BIT   PB3

#define D4_PORT PORTB
#define D4_DDR  DDRB
#define D4_BIT  PB2

#define D5_PORT PORTB
#define D5_DDR  DDRB
#define D5_BIT  PB5

#define D6_PORT PORTC
#define D6_DDR  DDRC
#define D6_BIT  PC0

#define D7_PORT PORTC
#define D7_DDR  DDRC
#define D7_BIT  PC1

//Declaraion de nuestras funciones
void lcd_init(void);
void lcd_send_command(uint8_t);
void lcd_write_character(uint8_t);
void lcd_write_word(uint8_t []);
void lcd_clear(void);
void lcd_goto_xy(uint8_t, uint8_t);

#endif