/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "keypad.h"
#include "string.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define PASSWORD_LENGTH 4
#define BT_LINE_MAX 32
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

UART_HandleTypeDef huart6;

/* USER CODE BEGIN PV */
static char password[PASSWORD_LENGTH + 3] = "P:0000\n";
static int current_password_length = 0;
static uint8_t rx_byte;                    // HAL drops each received byte here
static char    rx_build[BT_LINE_MAX + 1];  // line being assembled, byte by byte
static uint8_t rx_len = 0;                 // chars currently in rx_build
static uint8_t rx_discarding = 0;          // 1 = bad/too-long line, skip to next '\n'
static char *system_status = "SYSTEM LOCKED";

/* Hand-off from ISR to main loop.
 * ISR writes rx_line then sets line_ready = 1.
 * Main loop copies rx_line out, then clears line_ready = 0.
 * While line_ready == 1 the ISR will NOT touch rx_line.
 */
static char             rx_line[BT_LINE_MAX + 1];
static volatile uint8_t line_ready = 0;

/* Debug counters - watch these in the debugger's Live Expressions view */
static volatile uint32_t bt_lines_received = 0;
static volatile uint32_t bt_lines_dropped  = 0;  // main loop busy, or line too long
static volatile uint32_t bt_uart_errors    = 0;  // overrun / framing / noise
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MPU_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART6_UART_Init(void);
/* USER CODE BEGIN PFP */
void decode_keypad_buffer(void);   /* defined later in USER CODE 4; needs a prototype before main() */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */
	  extern volatile int keypad_character_buffer_index;  /* harmless if keypad.h already declares it */

	  /* Non-blocking PI1 pattern state */
	  uint8_t  led_pulses_left = 0;   /* ON pulses still to do (0 = idle) */
	  uint8_t  led_is_on       = 0;
	  uint32_t led_on_ms       = 0;
	  uint32_t led_off_ms      = 0;
	  uint32_t led_phase_start = 0;   /* tick when the current ON/OFF phase began */
	  uint32_t led_phase_len   = 0;   /* length of the current phase in ms */
  /* USER CODE END 1 */

  /* MPU Configuration--------------------------------------------------------*/
  MPU_Config();

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART6_UART_Init();
  /* USER CODE BEGIN 2 */
  HAL_UART_Receive_IT(&huart6, &rx_byte, 1);
  keypad_initialize();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
	    /* 1) Keypad -> UART: one buffered key per pass */
	    if (keypad_character_buffer_index > 0)
	    {
	      decode_keypad_buffer();
	    }

	    /* 2) Command lines from the phone ("G\n", "D\n", "A\n") */
	    if (line_ready)
	    {
	      char cmd[BT_LINE_MAX + 1];
	      uint8_t led_restart = 0;

	      memcpy(cmd, rx_line, sizeof(cmd));   /* copy out first ... */
	      line_ready = 0;                      /* ... then release the slot to the ISR */

	      if (strcmp(cmd, "G") == 0)           /* PI1 ON for 2 seconds */
	      {
	        led_on_ms = 2000;
	        led_off_ms = 0;
	        led_pulses_left = 1;
	        led_restart = 1;
	      }
	      else if (strcmp(cmd, "D") == 0)      /* PI1 rapid blink, 3 times */
	      {
	        led_on_ms = 100;
	        led_off_ms = 100;
	        led_pulses_left = 3;
	        led_restart = 1;
	      }
	      else if (strcmp(cmd, "A") == 0)      /* reset the entered password */
	      {
	        current_password_length = 0;
	        memcpy(password, "P:0000\n", sizeof(password));
	      }

	      if (led_restart)                     /* (re)start the pattern from a clean state */
	      {
	        HAL_GPIO_WritePin(GPIOI, GPIO_PIN_1, GPIO_PIN_RESET);
	        led_is_on = 0;
	        led_phase_len = 0;                 /* 0 => first step turns the LED on immediately */
	        led_phase_start = HAL_GetTick();
	      }
	    }

	    /* 3) Advance the PI1 pattern without blocking */
	    if (led_pulses_left > 0 && (HAL_GetTick() - led_phase_start) >= led_phase_len)
	    {
	      led_phase_start = HAL_GetTick();
	      if (led_is_on)
	      {
	        HAL_GPIO_WritePin(GPIOI, GPIO_PIN_1, GPIO_PIN_RESET);
	        led_is_on = 0;
	        led_pulses_left--;
	        led_phase_len = led_off_ms;
	      }
	      else
	      {
	        HAL_GPIO_WritePin(GPIOI, GPIO_PIN_1, GPIO_PIN_SET);
	        led_is_on = 1;
	        led_phase_len = led_on_ms;
	      }
	    }
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE3);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_NONE;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief USART6 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART6_UART_Init(void)
{

  /* USER CODE BEGIN USART6_Init 0 */

  /* USER CODE END USART6_Init 0 */

  /* USER CODE BEGIN USART6_Init 1 */

  /* USER CODE END USART6_Init 1 */
  huart6.Instance = USART6;
  huart6.Init.BaudRate = 9600;
  huart6.Init.WordLength = UART_WORDLENGTH_8B;
  huart6.Init.StopBits = UART_STOPBITS_1;
  huart6.Init.Parity = UART_PARITY_NONE;
  huart6.Init.Mode = UART_MODE_TX_RX;
  huart6.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart6.Init.OverSampling = UART_OVERSAMPLING_16;
  huart6.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
  huart6.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
  if (HAL_UART_Init(&huart6) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART6_Init 2 */

  /* USER CODE END USART6_Init 2 */

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOI_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_4, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOI, GPIO_PIN_1|GPIO_PIN_0, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOG, GPIO_PIN_7, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOH, GPIO_PIN_6, GPIO_PIN_RESET);

  /*Configure GPIO pin : PB4 */
  GPIO_InitStruct.Pin = GPIO_PIN_4;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : PI1 */
  GPIO_InitStruct.Pin = GPIO_PIN_1;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOI, &GPIO_InitStruct);

  /*Configure GPIO pin : PI0 */
  GPIO_InitStruct.Pin = GPIO_PIN_0;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOI, &GPIO_InitStruct);

  /*Configure GPIO pin : PG7 */
  GPIO_InitStruct.Pin = GPIO_PIN_7;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOG, &GPIO_InitStruct);

  /*Configure GPIO pins : PF10 PF9 PF8 */
  GPIO_InitStruct.Pin = GPIO_PIN_10|GPIO_PIN_9|GPIO_PIN_8;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOF, &GPIO_InitStruct);

  /*Configure GPIO pin : PA0 */
  GPIO_InitStruct.Pin = GPIO_PIN_0;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_FALLING;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pin : PH6 */
  GPIO_InitStruct.Pin = GPIO_PIN_6;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOH, &GPIO_InitStruct);

  /* EXTI interrupt init*/
  HAL_NVIC_SetPriority(EXTI0_IRQn, 9, 0);
  HAL_NVIC_EnableIRQ(EXTI0_IRQn);

  HAL_NVIC_SetPriority(EXTI9_5_IRQn, 9, 0);
  HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);

  HAL_NVIC_SetPriority(EXTI15_10_IRQn, 9, 0);
  HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
void decode_keypad_buffer(void){
	char nextCharacter = keypad_buffer_return();

	if (nextCharacter >= '0' && nextCharacter <= '9'){
		if (current_password_length < PASSWORD_LENGTH){
			password[2 + current_password_length] = nextCharacter;   // password[] is "P:dddd\n"
			current_password_length++;
		}
	}else if (nextCharacter == '#'){
		if (current_password_length == PASSWORD_LENGTH){             // only a complete PIN is sent
			HAL_UART_Transmit(&huart6, (uint8_t*)password, sizeof(password), 100);
			current_password_length = 0;
			memcpy(password, "P:0000\n", sizeof(password));
		}
	}else if (nextCharacter == '*'){
		char message[] = "C\n";
		HAL_UART_Transmit(&huart6, (uint8_t*)message, sizeof(message) - 1, 100);
		current_password_length = 0;
		memcpy(password, "P:0000\n", sizeof(password));
	}else if (nextCharacter == 'A'){
		char message[] = "M:HELP\n";
		HAL_UART_Transmit(&huart6, (uint8_t*)message, sizeof(message) - 1, 100);
	}else if (nextCharacter == 'B'){
		char message[] = "M:READY\n";
		HAL_UART_Transmit(&huart6, (uint8_t*)message, sizeof(message) - 1, 100);
	}else if (nextCharacter == 'C'){
		char message[] = "M:Enter Password!\n";
		HAL_UART_Transmit(&huart6, (uint8_t*)message, sizeof(message) - 1, 100);
	}else if (nextCharacter == 'D'){
		char message[] = "M:Press \'*\' to clear!\n";
		HAL_UART_Transmit(&huart6, (uint8_t*)message, sizeof(message) - 1, 100);
	}
}
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance != USART6)          // every UART shares this callback
    return;

  if (rx_byte == '\n')                    // ---- end of a message line ----
  {
    if (!rx_discarding && rx_len > 0)
    {
      if (!line_ready)                    // main loop took the previous line
      {
        memcpy(rx_line, rx_build, rx_len);
        rx_line[rx_len] = '\0';
        line_ready = 1;                   // <-- the "event" the main loop sees
        bt_lines_received++;
      }
      else
      {
        bt_lines_dropped++;               // main loop hasn't taken the last one yet
      }
    }
    rx_len = 0;                           // start fresh for the next line
    rx_discarding = 0;
  }
  else if (rx_byte != '\r')               // ignore CR if a terminal sends CR+LF
  {
    if (rx_discarding)
    {
      // skipping the rest of a bad line until '\n'
    }
    else if (rx_len < BT_LINE_MAX)
    {
      rx_build[rx_len++] = (char)rx_byte; // append
    }
    else
    {
      rx_discarding = 1;                  // too long - throw the whole line away
      bt_lines_dropped++;
    }
  }

  // RE-ARM on EVERY path - each call only listens for ONE byte.
  HAL_UART_Receive_IT(&huart6, &rx_byte, 1);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance != USART6)
    return;

  bt_uart_errors++;
  HAL_UART_Receive_IT(&huart6, &rx_byte, 1);   // returns HAL_BUSY (harmless) if still armed
}

/* USER CODE END 4 */

 /* MPU Configuration */

void MPU_Config(void)
{
  MPU_Region_InitTypeDef MPU_InitStruct = {0};

  /* Disables the MPU */
  HAL_MPU_Disable();

  /** Initializes and configures the Region and the memory to be protected
  */
  MPU_InitStruct.Enable = MPU_REGION_ENABLE;
  MPU_InitStruct.Number = MPU_REGION_NUMBER0;
  MPU_InitStruct.BaseAddress = 0x0;
  MPU_InitStruct.Size = MPU_REGION_SIZE_4GB;
  MPU_InitStruct.SubRegionDisable = 0x87;
  MPU_InitStruct.TypeExtField = MPU_TEX_LEVEL0;
  MPU_InitStruct.AccessPermission = MPU_REGION_NO_ACCESS;
  MPU_InitStruct.DisableExec = MPU_INSTRUCTION_ACCESS_DISABLE;
  MPU_InitStruct.IsShareable = MPU_ACCESS_SHAREABLE;
  MPU_InitStruct.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
  MPU_InitStruct.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;

  HAL_MPU_ConfigRegion(&MPU_InitStruct);
  /* Enables the MPU */
  HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);

}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
