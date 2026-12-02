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
#include "kernel.h"
#include "stm32f103xb.h"
#include "stm32f1xx_hal.h"
#include "stm32f1xx_hal_def.h"
#include "stm32f1xx_hal_tim.h"
#include "stm32f1xx_hal_uart.h"
#include <stdint.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
TIM_HandleTypeDef htim2;

UART_HandleTypeDef huart1;

/* USER CODE BEGIN PV */
#define EVENT_A (1U << 0)
#define EVENT_B (1U << 1)
#define EVENT_C (1U << 2)
#define EVENT_D (1U << 4)
#define EVENT_ISR (1U << 3)

#define STACK_WORDS 128

static uint32_t waiter_stack[STACK_WORDS] __attribute__((aligned(8)));
static uint32_t sender_stack[STACK_WORDS] __attribute__((aligned(8)));

static sem_t g_task_sem;
static mutex_t g_uart_mutex;
static queue_t g_data_queue;
static event_flags_t g_events;

static tcb_t waiter_tcb, sender_tcb;

static volatile uint32_t event_step;
static volatile int event_test_result;
static volatile int event_timer_start_result;
static volatile uint32_t event_any_result;
static volatile uint32_t event_isr_seen;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_TIM2_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static void event_waiter(void *arg)
{
  (void)arg;

  event_step = 1;
  event_flags_wait_all(&g_events, EVENT_A | EVENT_B);
  event_step = 2;

  event_flags_wait_all(&g_events, EVENT_C);
  event_step = 3;

  event_flags_wait_all(&g_events, EVENT_ISR);
  event_isr_seen = 1U;
  event_step = 4;

  uint32_t timeout_matched = 0;

  if(event_flags_wait_any_timeout(&g_events, EVENT_D, 20, &timeout_matched) != 0 || timeout_matched != 0)
  {
    event_test_result = -6;
    return;
  }

  event_step = 5;
  event_any_result = event_flags_wait_any(&g_events, EVENT_A | EVENT_D);

  if(event_any_result == EVENT_D)
  {
    event_step = 6;
  }
}

static void event_sender(void *arg)
{
  (void)arg;

  event_flags_set(&g_events, EVENT_A | EVENT_C);
  task_delay(20);

  if(event_step != 1)
  {
    event_test_result = -1;
    return;
  }

  event_flags_set(&g_events, EVENT_B);
  task_delay(20);

  if(event_step != 3)
  {
    event_test_result = -2;
    return;
  }

  __HAL_TIM_SET_COUNTER(&htim2, 0U);
  __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_UPDATE);

  event_timer_start_result = HAL_TIM_Base_Start_IT(&htim2);

  if(event_timer_start_result != HAL_OK)
  {
    event_test_result = -3;
    return;
  }

  task_delay(600);

  if(event_isr_seen != 1U)
  {
    event_test_result = -4;
    return;
  }

  task_delay(40);

  event_flags_set(&g_events, EVENT_D);

  task_delay(100);

  if(event_step != 6 || event_any_result != EVENT_D)
  {
    event_test_result = -5;
    return;
  }

  event_flags_set(&g_events, EVENT_A);

  if(event_flags_wait_all_timeout(&g_events, EVENT_A | EVENT_D, 20) != 0)
  {
    event_test_result = -7;
    return;
  }

  event_flags_set(&g_events, EVENT_B);

  if(event_flags_wait_all_timeout(&g_events, EVENT_A | EVENT_B, 20) != 1)
  {
    event_test_result = -8;
    return;
  }

  event_flags_set(&g_events, EVENT_A | EVENT_B);
  event_flags_clear(&g_events, EVENT_A);

  if((g_events.bits & EVENT_A) != 0 || (g_events.bits & EVENT_B) == 0)
  {
    event_test_result = -9;
    return;
  }

  event_flags_clear(&g_events, EVENT_B);

  if(g_events.bits != 0)
  {
    event_test_result = -10;
    return;
  }

  uint32_t edge_matched = 0;

  event_flags_set(&g_events, EVENT_C);

  if(event_flags_wait_any_timeout(&g_events, EVENT_C, 0, &edge_matched) != 1 || edge_matched != EVENT_C)
  {
    event_test_result = -11;
    return;
  }

  edge_matched = 0;

  if(event_flags_wait_any_timeout(&g_events, EVENT_C, 0, &edge_matched) != 0 || edge_matched != 0)
  {
    event_test_result = -12;
    return;
  }

  event_flags_set(&g_events, EVENT_A);

  if(event_flags_wait_all_timeout(&g_events, EVENT_A | EVENT_B, 0) != 0)
  {
    event_test_result = -13;
    return;
  }

  if(g_events.bits & EVENT_A == 0)
  {
    event_test_result = -14;
    return;
  }

  event_flags_clear(&g_events, EVENT_A);

  if(g_events.bits != 0)
  {
    event_test_result = -15;
    return;
  }

  event_test_result = 1;
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if(htim != &htim2)
  {
    return;
  }

  HAL_TIM_Base_Stop_IT(htim);

  event_flags_set_from_isr(&g_events, EVENT_ISR);
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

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
  MX_USART1_UART_Init();
  MX_TIM2_Init();
  /* USER CODE BEGIN 2 */
  sem_init(&g_task_sem, 0);
  mutex_init(&g_uart_mutex);
  queue_init(&g_data_queue);
  sw_timer_init(3);
  event_flags_init(&g_events);

  task_init(&waiter_tcb, waiter_stack, STACK_WORDS, event_waiter, NULL, 2U);
  task_init(&sender_tcb, sender_stack, STACK_WORDS, event_sender, NULL, 1U);

  rtos_start();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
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

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief TIM2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM2_Init(void)
{

  /* USER CODE BEGIN TIM2_Init 0 */

  /* USER CODE END TIM2_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM2_Init 1 */

  /* USER CODE END TIM2_Init 1 */
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 7199;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 4999;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM2_Init 2 */

  /* USER CODE END TIM2_Init 2 */

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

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
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_0|GPIO_PIN_1, GPIO_PIN_RESET);

  /*Configure GPIO pin : PC13 */
  GPIO_InitStruct.Pin = GPIO_PIN_13;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pins : PA0 PA1 */
  GPIO_InitStruct.Pin = GPIO_PIN_0|GPIO_PIN_1;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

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
