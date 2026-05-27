/*
 * GuitarHero.c
 *
 * Created: 21/05/2026 10:23:45 a. m.
 * Author : alexm
 */ 

#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/eeprom.h>
#include <avr/pgmspace.h>
#include <util/delay.h>
#include <string.h>
#include <stdlib.h>

#include "LCD.h"
#include "uart.h"
#include "canciones.h"

// CONFIGURACION DE PINES
// Botones con resistencias Pull-up internas
#define BTN_1 (1 << PD6)
#define BTN_2 (1 << PD7)
#define BTN_3 (1 << PB0)
#define BTN_4 (1 << PB1)

// Buzzer pasivo para salida de PWM.
#define BUZ_PIN (1 << PD4)
#define BUZ_PORT PORTD
#define BUZ_DDR DDRD

// CONFIGURACION DEL JUEGO
const uint16_t VELOCIDAD_INICIAL = 800; // Milisegundos entre notas en modo Aleatorio
const uint16_t VELOCIDAD_MINIMA = 300;  // Tope maximo de dificultad
const uint8_t PUNTOS_POR_TILE = 10;

#define EEPROMRESET     0xAE // Parche para forzar un formateo y borrar la "basura"
#define MAX_SCOREBOARD   5  // Top 5 para que quepa en los 1024 bytes de EEPROM
#define TOTAL_MODOS      10  // 1 Aleatorio + 10 Canciones

// ESTRUCTURAS 
typedef struct {
	char nombre[8];      // Nickname del jugador (7 chars + '\0')
	uint32_t score;      // Puntuacion maxima
	uint8_t nivel;       // Nivel de velocidad alcanzado
	uint8_t precision;   // % de notas acertadas
} ScoreEntry;

typedef struct {
	uint8_t columnas[20][4]; // Matriz logica que replica la pantalla (Filas y Carriles)
	uint32_t score;
	uint32_t high_score;
	uint16_t velocidad;
	uint8_t game_over;
	uint8_t modoCancion;     // 0 = Aleatorio, 1 = Cancion fija
	uint8_t cancionActual;
	uint16_t indiceNotaVisual;
	uint16_t indiceNotaAudio;
	uint8_t espaciadoVisual;
	uint8_t espaciadoAudio;
	uint16_t ticks_juego;    // Cuantas veces se ha movido la pantalla
	uint8_t nivel;
	uint32_t tiles_generados;
	uint32_t tiles_acertados;
	char jugador_actual[8];
} Juego;

Juego juego;
uint8_t modoCancionGlobal = 0;
uint8_t cancionSeleccionada = 0;

// HARDWARE 

volatile uint32_t sys_millis = 0;
volatile int32_t toggle_count = 0;

/*
 * TIMER 0 (Modo CTC)
 * Configurado para interrumpir cada 1 mili
 */
ISR(TIMER0_COMPA_vect) { 
	sys_millis++; 
}

/*
 * Retorna los milisegundos desde que el sistema encendio
 */
uint32_t millis_count() {
	uint32_t m; 
	cli(); 
	m = sys_millis; 
	sei(); 
	return m;
}


/*
 * Timer 1 Generador de Frecuencia de Audio (Modo CTC) conmuta el pin del buzzer para crear la onda cuadrada requerida
 */
ISR(TIMER1_COMPA_vect) {
	if (toggle_count != 0) {
		PIND = BUZ_PIN;
		if (toggle_count > 0) toggle_count--;
		} else {
		TIMSK1 &= ~(1 << OCIE1A);
		BUZ_PORT &= ~BUZ_PIN;
	}
}

// Apaga el buzzer de forma forzada
void muteBuzz() {
	cli(); 
	toggle_count = 0; 
	TIMSK1 &= ~(1 << OCIE1A); 
	BUZ_PORT &= ~BUZ_PIN; 
	sei();
}

/*
 * Genera una onda cuadrada de una frecuencia dada por cierta duracion
 * Matematica del Timer1 (16 MHz / Prescaler 64 = 250,000 Ticks por segundo)
 */
void tono(uint16_t freq, uint32_t duration) {
	if (freq == 0 || duration == 0) { 
		muteBuzz(); 
		return; 
	}
	
	// Cantidad total de cambios de estado (Toggle) requeridos
	int32_t total_toggles = ((uint32_t)freq * 2 * duration) / 1000;
	
	// Valor limite del comparador OCR1A = (16MHz / 64) / (2 * freq) - 1
	uint32_t ocr = (125000 / freq) - 1;
	
	cli();
	
	// Apagamos el reloj (para evitar glitches)
	TCCR1B &= ~((1 << CS12) | (1 << CS11) | (1 << CS10));

	// Configurar registros con el Timer apagado
	BUZ_PORT &= ~BUZ_PIN;     // Asegurar estado bajo
	OCR1A = ocr;			  // Cargar nuevo limite
	TCNT1 = 0;                // Reiniciar contador principal
	toggle_count = total_toggles;
	
	// Limpiar la "bandera fantasma" de interrupciones pasadas
	TIFR1 = (1 << OCF1A);
	
	// Encender la interrupción por comparacion
	TIMSK1 |= (1 << OCIE1A);
	
	// Encender el reloj
	TCCR1B |= (1 << CS11) | (1 << CS10);
	
	sei();
}

/*
 * Lee el estado de los 4 pines de los botones
 */
uint8_t leerBotones() {
	uint8_t estado = 0;
	if (!(PIND & BTN_1)) estado |= (1 << 0);
	if (!(PIND & BTN_2)) estado |= (1 << 1);
	if (!(PINB & BTN_3)) estado |= (1 << 2);
	if (!(PINB & BTN_4)) estado |= (1 << 3);
	return estado;
}

// FUNCIONES UART & INPUT 

/*
 * Convierte un numero de 32 bits en texto para imprimirlo en la terminal 
 */
void uart_escribir_uint32(uint32_t num) {
	char str[12]; 
	ltoa(num, str, 10); // ltoa = Long to ASCII (Base 10)
	uart_escribir_cadena(str);
}


/*
 * Pausa el juego en la terminal UART para pedirle al jugador su nombre
 */
void leer_nickname_uart(char* buffer, uint8_t max_len) {
	memset(buffer, 0, max_len); // Limpieza total para evitar basura residual
	uint8_t i = 0;
	uart_escribir_cadena("\r\n=================================\r\n");
	uart_escribir_cadena(" ESCRIBE TU NICKNAME (Max 7 letras)\r\n");
	uart_escribir_cadena(" Y PRESIONA ENTER: ");
	
	while(1) {
		while (!(UCSR0A & (1<<RXC0))); // Espera a que el usuario presione una tecla
		char c = UDR0;
		
		//Enter
		if (c == '\r' || c == '\n') {
			if (i > 0) {
				buffer[i] = '\0';
				uart_escribir_cadena("\r\n¡Registrado!\r\n");
				break;
			}
			//Borrar
			} else if (c == '\b' || c == 127) {
			if (i > 0) {
				i--;
				uart_escribir_cadena("\b \b");
			}
			// Si es una letra o numero valido
			} else if (i < max_len - 1 && c >= 32 && c <= 126) {
			buffer[i++] = c;
			while (!(UCSR0A & (1<<UDRE0)));
			UDR0 = c; //Muestra en pantalla la letra que acaba de teclear
		}
	}
}

// SCOREBOARD 

// Obtiene el ID del modo: 0 = Aleatorio, 1 a 8 = Canciones
uint8_t obtener_modo_id() {
	if (juego.modoCancion == 0) return 0;
	return juego.cancionActual + 1;
}

// Direcciones dinamicas de memoria
uint16_t addr_count(uint8_t modo) { 
	return 1 + modo; 
}

// Direccion de byte donde empieza la tabla del Top 5
uint16_t addr_board(uint8_t modo) { 
	return 20 + (modo * MAX_SCOREBOARD * sizeof(ScoreEntry)); 
}

// Arranque de la EEPROM
void init_eeprom() {
	if (eeprom_read_byte((uint8_t*)0) != EEPROMRESET) {
		eeprom_update_byte((uint8_t*)0, EEPROMRESET);
		for(int i = 0; i < TOTAL_MODOS; i++) {
			eeprom_update_byte((uint8_t*)addr_count(i), 0); 
		}
	}
}

//Lee de la EEPROM el primer lugar 
uint32_t leerHighScore() {
	uint8_t modo = obtener_modo_id();
	uint8_t count = eeprom_read_byte((uint8_t*)addr_count(modo));
	if (count > 0 && count <= MAX_SCOREBOARD) {
		ScoreEntry top_entry;
		// Lee solo el primer bloque (el 1er lugar)
		eeprom_read_block(&top_entry, (const void*)addr_board(modo), sizeof(ScoreEntry));
		return top_entry.score; 
	}
	return 0;
}

//Logica principal del scoreboard
void procesarScoreboardArcade(char* nombre, uint32_t score, uint8_t nivel, uint8_t precision) {
	uint8_t modo = obtener_modo_id();
	uint16_t mem_count = addr_count(modo);
	uint16_t mem_board = addr_board(modo);

	//Leer cuantos registros existen en esta cancion
	uint8_t count = eeprom_read_byte((uint8_t*)mem_count);
	if (count > MAX_SCOREBOARD) count = 0; 

	//Cargar el TOP actual a la RAM
	ScoreEntry entries[MAX_SCOREBOARD];
	for (int i = 0; i < count; i++) {
		eeprom_read_block(&entries[i], (const void*)(mem_board + (i * sizeof(ScoreEntry))), sizeof(ScoreEntry));
	}

	//Buscar en que posición quedaste (insertPos)
	int insertPos = count;
	for (int i = 0; i < count; i++) {
		if (score > entries[i].score) { 
			insertPos = i; 
			break; 
		}
	}

	// Si lograste entrar al Top, desplazar a los de abajo
	if (insertPos < MAX_SCOREBOARD - 1) {
		for (int i = (count < MAX_SCOREBOARD ? count : MAX_SCOREBOARD - 1) - 1; i >= insertPos; i--) {
			if (i + 1 < MAX_SCOREBOARD) entries[i + 1] = entries[i];
		}
	}

	//Guardamos los datos en la respectiva posicion
	uint8_t entro_al_top = 0;
	if (insertPos < MAX_SCOREBOARD) {
		strncpy(entries[insertPos].nombre, nombre, 7);
		entries[insertPos].nombre[7] = '\0'; // Asegurar que es un string valido
		entries[insertPos].score = score;
		entries[insertPos].nivel = nivel;
		entries[insertPos].precision = precision;
		if (count < MAX_SCOREBOARD) count++;
		entro_al_top = 1;
	}

	for (int i = 0; i < count; i++) {
		eeprom_update_block(&entries[i], (void*)(mem_board + (i * sizeof(ScoreEntry))), sizeof(ScoreEntry));
	}
	eeprom_update_byte((uint8_t*)mem_count, count);

	//Tablero en consola
	uart_escribir_cadena("\r\n=================================\r\n");
	uart_escribir_cadena("      TOP 5 - ");
	if (modo == 0) uart_escribir_cadena("MODO ALEATORIO\r\n");
	else {
		Cancion c = CANCIONES[modo - 1];
		uart_escribir_cadena(c.nombre);
		uart_escribir_cadena("\r\n");
	}
	uart_escribir_cadena("=================================\r\n");
	
	for (int i = 0; i < count; i++) {
		char buf[5];
		uart_escribir_cadena(itoa(i+1, buf, 10)); // Imprime el lugar del top
		uart_escribir_cadena(".- ");
		uart_escribir_cadena(entries[i].nombre);
		uart_escribir_cadena("\t Puntos: ");
		uart_escribir_uint32(entries[i].score);
		uart_escribir_cadena("\r\n");
	}
	
	uart_escribir_cadena("\r\n=================================\r\n");
	uart_escribir_cadena("TU PARTIDA: ");
	uart_escribir_cadena(nombre);
	uart_escribir_cadena(" | Puntos: ");
	uart_escribir_uint32(score);
	uart_escribir_cadena("\r\n");

	if (entro_al_top) uart_escribir_cadena("¡FELICIDADES! ENTRASTE AL TOP 5.\r\n");
	else              uart_escribir_cadena("Buena partida, pero no alcanzo.\r\n");
	uart_escribir_cadena("=================================\r\n");
}

// LOGICA GRAFICA 

/*
 * Dibuja o borra un cuadrito en una coordenada especifica de la LCD, Si es la ultima fila, dibuja un guion bajo '_' 
 * para que el jugador sepa donde debe presionar
 */
void dibujarTile(uint8_t fila, uint8_t col, uint8_t activo) {
	lcd_goto_xy(col, fila);
	if (activo) {
		lcd_write_character(255);
		} else {
		if (fila == 19) lcd_write_word((uint8_t*)"_");
		else            lcd_write_word((uint8_t*)" ");
	}
}

void actualizarLCD() {
	for (uint8_t fila = 0; fila < 20; fila++) {
		for (uint8_t col = 0; col < 4; col++) {
			dibujarTile(fila, col, juego.columnas[fila][col]);
		}
	}
}


/*
 * Se encarga de meter una nueva nota en la fila superior de la pantalla
 */
void generarTile() {
	if (juego.modoCancion == 1) { //Cancion Real
		Cancion c = CANCIONES[juego.cancionActual];
		if (juego.indiceNotaVisual >= c.longitud) return; // Ya no hay mas notas
		
		if (juego.espaciadoVisual > 0) { 
			juego.espaciadoVisual--; 
			return; 
		}
		
		// Extrae la siguiente nota desde la memoria Flash a la RAM
		NotaMusical notaSiguiente;
		memcpy_P(&notaSiguiente, &c.notas[juego.indiceNotaVisual], sizeof(NotaMusical));
		
		if (notaSiguiente.frecuencia == 0) { // Es un silencio musical
			juego.espaciadoVisual = notaSiguiente.duracion > 0 ? notaSiguiente.duracion - 1 : 0;
			juego.indiceNotaVisual++;
			return;
		}
		
		// Si una nota la inyecta en la columna correspondiente
		uint8_t col = notaSiguiente.columna;
		juego.indiceNotaVisual++;
		juego.espaciadoVisual = notaSiguiente.duracion > 0 ? notaSiguiente.duracion - 1 : 0;
		juego.columnas[0][col] = 1;
		juego.tiles_generados++;
		} else {// Modo Aleatorio 
		if (juego.espaciadoVisual > 0) { 
			juego.espaciadoVisual--; 
			return; 
		}
		uint8_t col = rand() % 4;
		juego.espaciadoVisual = 2 + (rand() % 2); // Separacion aleatoria entre notas
		if (juego.columnas[0][col] == 0 && juego.columnas[1][col] == 0) {
			juego.columnas[0][col] = 1;
			juego.tiles_generados++;
		}
	}
}

/*
 * Desplaza toda la matriz de notas una fila hacia abajo
  */
void moverTiles() {
	// Recorre la pantalla de abajo hacia arriba para no sobreescribir datos
	for (int8_t fila = 18; fila >= 0; fila--) {
		for (uint8_t col = 0; col < 4; col++) {
			juego.columnas[fila + 1][col] = juego.columnas[fila][col];
		}
	}
	// Limpia la fila de arriba para recibir nuevas notas
	for (uint8_t col = 0; col < 4; col++) { 
		juego.columnas[0][col] = 0; 
	}
	generarTile();
	juego.ticks_juego++;
}

/*
 * Saca las notas de la memoria Flash y dispara el Timer1 para hacerlas sonar
 */
void gestionarAudio() {
	if (juego.modoCancion == 1 && juego.ticks_juego >= 19) {
		Cancion c = CANCIONES[juego.cancionActual];
		if (juego.indiceNotaAudio >= c.longitud) { 
			juego.game_over = 1; 
			return; 
		}
		if (juego.espaciadoAudio > 0) { 
			juego.espaciadoAudio--; 
			return; 
		}

		NotaMusical notaAudio;
		memcpy_P(&notaAudio, &c.notas[juego.indiceNotaAudio], sizeof(NotaMusical));

		if (notaAudio.frecuencia != 0) {
			// El multiplicador genera un mini silencio entre notas iguales para que no suene como un solo pitido largo
			tone_c(notaAudio.frecuencia, (notaAudio.duracion * juego.velocidad * 9) / 10);
			} else {
			muteBuzz();
		}
		juego.indiceNotaAudio++;
		juego.espaciadoAudio = notaAudio.duracion > 0 ? notaAudio.duracion - 1 : 0;
	}
}

/*
 * Verifica si el usuario presiono el boton en el momento exacto.
 */
void verificarBoton(uint8_t col) {
	// HITBOX Solo acepta la linea de meta (19) o exactamente un cuadrito antes (18)
	if (juego.columnas[19][col] == 1 || juego.columnas[18][col] == 1) {
		
		// Borramos la nota visualmente donde la "atrapaste"
		if (juego.columnas[19][col] == 1) juego.columnas[19][col] = 0;
		else juego.columnas[18][col] = 0;
		
		juego.score += PUNTOS_POR_TILE;
		juego.tiles_acertados++;
		
		// Impresion del puntaje
		uart_escribir_cadena("Puntos: ");
		uart_escribir_uint32(juego.score);
		uart_escribir_cadena("\r\n");
		
		// Si es modo aleatorio, emite un tono rapido y aumenta la velocidad cada 50 puntos
		if (juego.modoCancion == 0) {
			tone_c(FRECUENCIAS[col], 150);
			if (juego.score % 50 == 0 && juego.velocidad > VELOCIDAD_MINIMA) {
				juego.velocidad -= 10;
				juego.nivel++;
			}
		}
		if (juego.score > juego.high_score) juego.high_score = juego.score;
	}
}

// Menu y FLujo

/*
 * Menu en la pantalla LCD incluye desplazamiento para los nombres largos 
 */
void seleccionarCancion() {
	lcd_clear();
	lcd_goto_xy(0, 3); lcd_write_word((uint8_t*)"SEL. CANCION");
	
	uint8_t seleccion = 0;
	uint8_t actualizar = 1;
	int scrollIndex = 0, direccion = 1;
	uint8_t esperandoPausa = 1;
	uint32_t tiempoPausa = millis_count();
	uint32_t tiempoUltimoScroll = millis_count();
	uint8_t btnAnterior = 0;
	
	while (1) {
		uint8_t btnActual = leerBotones();
		
		if (seleccion > 0) {
			Cancion c = CANCIONES[seleccion - 1];
			int len = strlen(c.nombre);
			if (len > 16) {
				if (esperandoPausa) {
					// Espera 3 segundos antes de invertir la direccion del texto
					if (millis_count() - tiempoPausa > 3000) { 
						esperandoPausa = 0; 
						tiempoUltimoScroll = millis_count(); 
						}
					} else {
					if (millis_count() - tiempoUltimoScroll > 350) {
						scrollIndex += direccion;
						if (scrollIndex >= len - 16) { 
							scrollIndex = len - 16; 
							direccion = -1; 
							esperandoPausa = 1; 
							tiempoPausa = millis_count(); 
							}
						else if (scrollIndex <= 0) { 
							scrollIndex = 0; 
							direccion = 1; 
							esperandoPausa = 1; 
							tiempoPausa = millis_count(); 
						}
						tiempoUltimoScroll = millis_count();
						actualizar = 2;
					}
				}
			}
		}

		if (actualizar > 0) {
			if (actualizar == 1) {
				lcd_goto_xy(2, 0);
				if (seleccion == 0) lcd_write_word((uint8_t*)"> ALEATORIO     ");
				else                lcd_write_word((uint8_t*)">               ");
				
				lcd_goto_xy(3, 0);
				lcd_write_word((uint8_t*)"Btns: < >  OK:1 ");
			}
			if (seleccion > 0) {
				lcd_goto_xy(2, 2);
				char buffer[17];
				Cancion c = CANCIONES[seleccion - 1];
				int len = strlen(c.nombre);
				if (len <= 16) {
					strncpy(buffer, c.nombre, 16); buffer[16] = '\0';
					for(int i = len; i < 16; i++) buffer[i] = ' ';
					} else {
					strncpy(buffer, c.nombre + scrollIndex, 16); 
					buffer[16] = '\0';
				}
				lcd_write_word((uint8_t*)buffer);
			}
			actualizar = 0;
		}
		
		if (btnActual != btnAnterior) {
			if ((btnActual & (1<<1))) { // Derecha
				if (seleccion < NUM_CANCIONES) seleccion++;
				actualizar = 1; scrollIndex = 0; direccion = 1; esperandoPausa = 1; tiempoPausa = millis_count();
			}
			if ((btnActual & (1<<2))) { // Izquierda
				if (seleccion > 0) seleccion--;
				actualizar = 1; scrollIndex = 0; direccion = 1; esperandoPausa = 1; tiempoPausa = millis_count();
			}
			if ((btnActual & (1<<0))) { // OK
				break;
			}
		}
		btnAnterior = btnActual;
		_delay_ms(10);
	}
	
	if (seleccion == 0) modoCancionGlobal = 0;
	else { 
		modoCancionGlobal = 1; 
		cancionSeleccionada = seleccion - 1; 
	}
}

//Logica de juego terminado
void gameOver() {
	lcd_clear();
	lcd_goto_xy(0, 4); 
	lcd_write_word((uint8_t*)"FIN DEL JUEGO");
	lcd_goto_xy(1, 1); 
	lcd_write_word((uint8_t*)"Revisa la consola");
	lcd_goto_xy(2, 2); 
	lcd_write_word((uint8_t*)"SCORE: ");
	char scoreStr[10]; 
	ltoa(juego.score, scoreStr, 10); 
	lcd_write_word((uint8_t*)scoreStr);
	
	uint8_t precision = 0;
	if (juego.tiles_generados > 0) precision = (juego.tiles_acertados * 100) / juego.tiles_generados;
	
	// Intenta guardar en la EEPROM e imprime los resultados en UART
	procesarScoreboardArcade(juego.jugador_actual, juego.score, juego.nivel, precision);

	_delay_ms(2000);
	lcd_goto_xy(3, 2); 
	lcd_write_word((uint8_t*)"Btn para menu...");

	while (1) {
		if (leerBotones() != 0) { 
			_delay_ms(200); 
			return; 
		}
		_delay_ms(10);
	}
}

//Configuracion del sistema
void setup_hardware() {
	BUZ_DDR |= BUZ_PIN;
	
	// Botones Pull-up 
	DDRD &= ~(BTN_1 | BTN_2); PORTD |= (BTN_1 | BTN_2);
	DDRB &= ~(BTN_3 | BTN_4); PORTB |= (BTN_3 | BTN_4);

	//Configuracion del TIMER0 en modo CTC
	TCCR0A = (1 << WGM01);
	TCCR0B = (1 << CS01) | (1 << CS00);
	OCR0A = 249;
	TIMSK0 |= (1 << OCIE0A);

	//Configuracion base del TIMER1 
	TCCR1A = 0;
	TCCR1B = (1 << WGM12) | (1 << CS11) | (1 << CS10);

	sei();

	uart_inicializar(103);
	_delay_ms(100);
	
	init_eeprom(); // Inicializa o formatea la memoria en el arranque
	
	lcd_init();
	_delay_ms(50);
}

// Main Loop
int main(void) {
	setup_hardware();
	srand(millis_count());

	while (1) {
		seleccionarCancion();
		
		// Reset total de la estructura del juego
		memset(&juego, 0, sizeof(Juego));
		juego.modoCancion = modoCancionGlobal;
		juego.cancionActual = cancionSeleccionada;
		
		if (juego.modoCancion == 1) {
			Cancion c = CANCIONES[juego.cancionActual];
			juego.velocidad = c.tempo;
			} else {
			juego.velocidad = VELOCIDAD_INICIAL;
		}
		
		juego.high_score = leerHighScore();
		juego.nivel = 1;

		lcd_clear();
		lcd_goto_xy(1, 0); 
		lcd_write_word((uint8_t*)"Ingresa tu nickname");
		lcd_goto_xy(2, 4); 
		lcd_write_word((uint8_t*)"en consola...");
		
		leer_nickname_uart(juego.jugador_actual, 8);

		lcd_clear();
		lcd_goto_xy(0, 4); lcd_write_word((uint8_t*)"PREPARATE...");
		_delay_ms(1500);
		lcd_clear();

		uint32_t tiempoAnterior = millis_count();
		uint8_t botonesAnteriores = 0;

		//LOOP principal de la partida
		while (!juego.game_over) {
			uint8_t botonesActuales = leerBotones();

			for (int i = 0; i < 4; i++) {
				if ((botonesActuales & (1 << i)) && !(botonesAnteriores & (1 << i))) {
					verificarBoton(i);
					actualizarLCD();
				}
			}
			botonesAnteriores = botonesActuales;

			uint32_t tiempoActual = millis_count();
			if (tiempoActual - tiempoAnterior >= juego.velocidad) {
				tiempoAnterior = tiempoActual;
				moverTiles();
				gestionarAudio();
				actualizarLCD();
			}
			_delay_ms(5);
		}
		
		gameOver();
	}
	return 0;
}