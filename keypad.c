/**
 * @file :  keypad.c
 * @author : Robert Cromer
 * @brief :  Contains the functions needed to use the keypad (STM32 HAL version)
 */

#include "stm32f7xx_hal.h"
#include <stdint.h>
#include "keypad.h"

void keypad_idle(void);
void keypad_activate(void);
void keypad_scan(void);
void keypad_enable_interrupts(void);
void keypad_disable_interrupts(void);

/**
 * The number of rows and columns on the keypad
 */
#define KEYPAD_ROW_COLUMN_NUMBER 4

/**
 * Interrupt preemption priority for the keypad (same as the original 9UL << 4
 * with HAL's default NVIC_PRIORITYGROUP_4).
 */
#define KEYPAD_INTERRUPT_PRIORITY 9U

/**
 * EXTI lines used by the keypad rows: EXTI0 (PA0), EXTI8 (PF8), EXTI9 (PF9), EXTI10 (PF10)
 */
#define KEYPAD_EXTI_MASK (GPIO_PIN_0 | GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10)

/**
 * Set to 1 if CubeMX did NOT generate EXTI0_IRQHandler, EXTI9_5_IRQHandler and
 * EXTI15_10_IRQHandler in stm32f7xx_it.c. Leave at 0 otherwise, or you will get
 * "multiple definition" linker errors.
 */
#ifndef KEYPAD_DEFINE_IRQ_HANDLERS
#define KEYPAD_DEFINE_IRQ_HANDLERS 0
#endif

/**
 * A character mapping of the keypad
 */
const char keypad_map[KEYPAD_ROW_COLUMN_NUMBER][KEYPAD_ROW_COLUMN_NUMBER] =
		{{'1', '2', '3', 'A'},
		 {'4', '5', '6', 'B'},
		 {'7', '8', '9', 'C'},
		 {'*', '0', '#', 'D'}};

volatile char keypad_character_buffer[CHAR_BUFFER_SIZE];
volatile int keypad_character_buffer_index = 0;

/**
 * A mapping of the rows to the GPIO port they are connected to
 */
static GPIO_TypeDef* const ROW_GPIO_PORTS[KEYPAD_ROW_COLUMN_NUMBER] = {GPIOF, GPIOF, GPIOF, GPIOA};

/**
 * A mapping of the rows to their GPIO pins
 */
static const uint16_t ROW_GPIO_PINS[KEYPAD_ROW_COLUMN_NUMBER] = {GPIO_PIN_8, GPIO_PIN_9, GPIO_PIN_10, GPIO_PIN_0};

/**
 * A mapping of the columns to the GPIO port they are connected to
 */
static GPIO_TypeDef* const COLUMN_GPIO_PORTS[KEYPAD_ROW_COLUMN_NUMBER] = {GPIOH, GPIOI, GPIOG, GPIOB};

/**
 * A mapping of the columns to their GPIO pins
 */
static const uint16_t COLUMN_GPIO_PINS[KEYPAD_ROW_COLUMN_NUMBER] = {GPIO_PIN_6, GPIO_PIN_0, GPIO_PIN_7, GPIO_PIN_4};


/* ---------------------------------------------------------------------------
 * Small helpers around HAL_GPIO_Init
 * ------------------------------------------------------------------------- */

/** Drives the pin to `level` and configures it as a push-pull output. */
static void keypad_pin_output(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState level){
	GPIO_InitTypeDef gpio = {0};

	// Preload the output latch so the pin never glitches when it becomes an output
	HAL_GPIO_WritePin(port, pin, level);

	gpio.Pin   = pin;
	gpio.Mode  = GPIO_MODE_OUTPUT_PP;
	gpio.Pull  = GPIO_NOPULL;
	gpio.Speed = GPIO_SPEED_FREQ_LOW;
	HAL_GPIO_Init(port, &gpio);
}

/** Configures the pin as an input with pull-up. `mode` is GPIO_MODE_INPUT or GPIO_MODE_IT_FALLING. */
static void keypad_pin_input_pullup(GPIO_TypeDef *port, uint16_t pin, uint32_t mode){
	GPIO_InitTypeDef gpio = {0};

	gpio.Pin  = pin;
	gpio.Mode = mode;
	gpio.Pull = GPIO_PULLUP;
	HAL_GPIO_Init(port, &gpio);
}

/** Short busy-wait. HAL_Delay must NOT be used here: this runs inside an ISR (see notes). */
static void keypad_settle(void){
	for (volatile int d = 0; d < 500; d++) __NOP();
}


/**
 * Initializes the following pins for the connections listed below:
 * D3 (B4)  -> Keypad pin 1 (column 3)
 * D4 (G7)  -> Keypad pin 2 (column 2)
 * D5 (I0)  -> Keypad pin 3 (column 1)
 * D6 (H6)  -> Keypad pin 4 (column 0)
 * A0 (A0)  -> Keypad pin 5 (Row 3)
 * A1 (F10) -> Keypad pin 6 (Row 2)
 * A2 (F9)  -> Keypad pin 7 (Row 1)
 * A3 (F8)  -> Keypad pin 8 (Row 0)
 *
 * The following interrupts are also set up so that a row going low triggers
 * a keypad read: EXTI0, EXTI8, EXTI9, EXTI10
 */
void keypad_initialize(void){
	// Ensures that the necessary GPIO clocks are enabled
	__HAL_RCC_GPIOA_CLK_ENABLE();
	__HAL_RCC_GPIOB_CLK_ENABLE();
	__HAL_RCC_GPIOF_CLK_ENABLE();
	__HAL_RCC_GPIOG_CLK_ENABLE();
	__HAL_RCC_GPIOH_CLK_ENABLE();
	__HAL_RCC_GPIOI_CLK_ENABLE();

	// Puts the keypad in the idle state. This also configures the row pins as
	// falling-edge EXTI inputs (HAL_GPIO_Init enables the SYSCFG clock and sets
	// the SYSCFG/EXTI mapping, trigger and mask).
	keypad_idle();

	HAL_NVIC_SetPriority(EXTI0_IRQn,     KEYPAD_INTERRUPT_PRIORITY, 0);
	HAL_NVIC_SetPriority(EXTI9_5_IRQn,   KEYPAD_INTERRUPT_PRIORITY, 0);
	HAL_NVIC_SetPriority(EXTI15_10_IRQn, KEYPAD_INTERRUPT_PRIORITY, 0);
	HAL_NVIC_EnableIRQ(EXTI0_IRQn);
	HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);
	HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);

	__HAL_GPIO_EXTI_CLEAR_IT(KEYPAD_EXTI_MASK);
	keypad_enable_interrupts();
}

/**
 * Idle state: the rows are inputs with pull-up that raise a falling-edge
 * interrupt, and the columns are driven low, so a key press pulls a row low.
 * D3 (B4)  -> output low
 * D4 (G7)  -> output low
 * D5 (I0)  -> output low
 * D6 (H6)  -> output low
 * A0 (A0)  -> input pull-up, falling-edge EXTI
 * A1 (F10) -> input pull-up, falling-edge EXTI
 * A2 (F9)  -> input pull-up, falling-edge EXTI
 * A3 (F8)  -> input pull-up, falling-edge EXTI
 */
void keypad_idle(void){
	for (int i = 0; i < KEYPAD_ROW_COLUMN_NUMBER; i++){
		keypad_pin_input_pullup(ROW_GPIO_PORTS[i], ROW_GPIO_PINS[i], GPIO_MODE_IT_FALLING);
	}
	for (int j = 0; j < KEYPAD_ROW_COLUMN_NUMBER; j++){
		keypad_pin_output(COLUMN_GPIO_PORTS[j], COLUMN_GPIO_PINS[j], GPIO_PIN_RESET);
	}
}

/**
 * Scan state: the columns are inputs with pull-up and the rows are driven high.
 * Row interrupts are masked first so the pin changes don't trigger the ISR.
 * D3 (B4)  -> input pull-up
 * D4 (G7)  -> input pull-up
 * D5 (I0)  -> input pull-up
 * D6 (H6)  -> input pull-up
 * A0 (A0)  -> output high
 * A1 (F10) -> output high
 * A2 (F9)  -> output high
 * A3 (F8)  -> output high
 */
void keypad_activate(void){
	keypad_disable_interrupts();

	for (int j = 0; j < KEYPAD_ROW_COLUMN_NUMBER; j++){
		keypad_pin_input_pullup(COLUMN_GPIO_PORTS[j], COLUMN_GPIO_PINS[j], GPIO_MODE_INPUT);
	}
	for (int i = 0; i < KEYPAD_ROW_COLUMN_NUMBER; i++){
		keypad_pin_output(ROW_GPIO_PORTS[i], ROW_GPIO_PINS[i], GPIO_PIN_SET);
	}
}

void keypad_scan(void){
	char scanned_character = 0;
	keypad_activate();
	keypad_settle();

	for (int i = 0; i < KEYPAD_ROW_COLUMN_NUMBER; i++){
		HAL_GPIO_WritePin(ROW_GPIO_PORTS[i], ROW_GPIO_PINS[i], GPIO_PIN_RESET);  // row low
		keypad_settle();
		for (int j = 0; j < KEYPAD_ROW_COLUMN_NUMBER; j++){
			if (HAL_GPIO_ReadPin(COLUMN_GPIO_PORTS[j], COLUMN_GPIO_PINS[j]) == GPIO_PIN_RESET){
				scanned_character = keypad_map[i][j];
				break;
			}
		}
		HAL_GPIO_WritePin(ROW_GPIO_PORTS[i], ROW_GPIO_PINS[i], GPIO_PIN_SET);    // row high
		if (scanned_character) break;
	}

	if (scanned_character && keypad_character_buffer_index < CHAR_BUFFER_SIZE){
		keypad_character_buffer[keypad_character_buffer_index++] = scanned_character;
	}
}

static void keypad_handle_press(void){
	keypad_disable_interrupts();
	keypad_scan();                           // switches pins to scan state
	keypad_idle();                           // restores idle pins (re-arms the row EXTI config)
	__HAL_GPIO_EXTI_CLEAR_IT(KEYPAD_EXTI_MASK); // clear edges caused by the scan
	keypad_enable_interrupts();
}

/**
 * Returns the next value in the keypad character buffer
 */
char keypad_buffer_return(void){
	char next_value = 0;
	uint32_t primask = __get_PRIMASK();
	__disable_irq();
	if (keypad_character_buffer_index > 0){
		next_value = keypad_character_buffer[0];
		for (int i = 1; i < keypad_character_buffer_index; i++){
			keypad_character_buffer[i - 1] = keypad_character_buffer[i];
		}
		keypad_character_buffer_index--;
	}
	__set_PRIMASK(primask);
	return next_value;
}

/**
 * Called by HAL_GPIO_EXTI_IRQHandler() (which has already cleared the pending
 * flag of the pin that fired). If you already define this function elsewhere,
 * for example for a user button, move the keypad check into that one.
 */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin){
	if (GPIO_Pin & KEYPAD_EXTI_MASK){
		keypad_handle_press();
	}
}

#if KEYPAD_DEFINE_IRQ_HANDLERS
void EXTI0_IRQHandler(void){     HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_0); }
void EXTI9_5_IRQHandler(void){   HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_8);
                                 HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_9); }
void EXTI15_10_IRQHandler(void){ HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_10); }
#endif

/* HAL has no mask/unmask macro for EXTI lines, so the interrupt mask register is used directly. */
void keypad_enable_interrupts(void){
	EXTI->IMR |= KEYPAD_EXTI_MASK;
}

void keypad_disable_interrupts(void){
	EXTI->IMR &= ~((uint32_t)KEYPAD_EXTI_MASK);
}
