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
#define TEST_REGRESSION  0
#define TEST_IRQ_WAKE    1
#define TEST_IRQ_FULL    2

#ifndef MINIRTOS_TEST
#define MINIRTOS_TEST TEST_IRQ_FULL  /* 改这一行切换测试 */
#endif

#if MINIRTOS_TEST != TEST_REGRESSION && \
    MINIRTOS_TEST != TEST_IRQ_WAKE && \
    MINIRTOS_TEST != TEST_IRQ_FULL
#error "Invalid MINIRTOS_TEST"
#endif

#define IRQ_QUEUE_TEST_FULL (MINIRTOS_TEST == TEST_IRQ_FULL)

#define STACK_WORDS 128

#define QUEUE_TEST_TOTAL 10U

static uint32_t task_a_stack[STACK_WORDS] __attribute__((aligned(8)));
static uint32_t task_b_stack[STACK_WORDS] __attribute__((aligned(8)));
tcb_t task_a, task_b;

static sem_t g_task_sem;
static mutex_t g_uart_mutex;
static queue_t g_data_queue;

#if MINIRTOS_TEST == TEST_REGRESSION
#define DEMO_ROUNDS 1024U

static uint32_t task_c_stack[STACK_WORDS] __attribute__((aligned(8)));
static tcb_t task_c;
static volatile uint32_t demo_sent, demo_received, demo_timeouts, demo_error;
static volatile uint32_t a_stack_free_bytes = UINT32_MAX;
static volatile uint32_t b_stack_free_bytes = UINT32_MAX;
#else
static volatile uint32_t irq_queue_step, irq_queue_value;
static volatile int irq_queue_send_result = -1;
#endif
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
#if MINIRTOS_TEST == TEST_REGRESSION
static void demo_producer(void *arg)
{
  (void)arg;
  uint32_t sequence = 1;

  while(sequence <= DEMO_ROUNDS)
  {
    sem_take(&g_task_sem);
    task_delay(5);

    if(queue_send(&g_data_queue, sequence) != QUEUE_OK)
    {
      demo_error = 2;
      Error_Handler();
      return;
    }

    demo_sent = sequence;

    if((sequence % 64) == 0)
    {
      a_stack_free_bytes = task_stack_free_bytes(&task_a);
    }

    sequence++;
  }
}

static void demo_consumer(void *arg)
{
  (void)arg;
  uint32_t expected = 1;

  while(expected <= DEMO_ROUNDS)
  {
    uint32_t value = 0;

    if(queue_receive_timeout(&g_data_queue, &value, 20) != QUEUE_TIMEOUT)
    {
      demo_error = 1;
      Error_Handler();
      return;
    }
    demo_timeouts++;

    sem_give(&g_task_sem);

    if(queue_receive_timeout(&g_data_queue, &value, 200) != QUEUE_OK)
    {
      demo_error = 3;
      Error_Handler();
      return;
    }

    if(value != expected)
    {
      demo_error = 4;
      Error_Handler();
      return;
    }

    demo_received = value;

    if((value % 64) == 0)
    {
      b_stack_free_bytes = task_stack_free_bytes(&task_b);
    }
    
    expected++;
  }
}

static void demo_reporter(void *arg)
{
  (void)arg;
  static const uint8_t pass[] = "MiniRTOS: PASS\r\n";
  static const uint8_t fail[] = "MiniRTOS: FAIL\r\n";
  uint32_t start = HAL_GetTick();

  while(task_a.state != TASK_EXITED || task_b.state != TASK_EXITED)
  {
    if((uint32_t)(HAL_GetTick() - start) >= 60000)
    {
      HAL_UART_Transmit(&huart1, fail, sizeof(fail) - 1, 100);
      return;
    }

    task_delay(100);
  }

  if(demo_sent == DEMO_ROUNDS && demo_received == DEMO_ROUNDS && demo_timeouts == DEMO_ROUNDS &&
    demo_error == 0 && a_stack_free_bytes != UINT32_MAX && a_stack_free_bytes != 0 &&
    b_stack_free_bytes != UINT32_MAX && b_stack_free_bytes != 0 &&
    g_stack_fault_task == NULL)
    {
      HAL_UART_Transmit(&huart1, pass, sizeof(pass) - 1, 100);
    }
    else
    {
      HAL_UART_Transmit(&huart1, fail, sizeof(fail) - 1U, 100U);
    }
}
#else
static void irq_queue_receiver(void *arg)
{
  (void)arg;
  uint32_t value = 0;

  irq_queue_step = 1;

#if IRQ_QUEUE_TEST_FULL
  if(sem_take_timeout(&g_task_sem, 2000) != SEM_OK || irq_queue_step != 3 || irq_queue_send_result != QUEUE_FULL)
  {
    Error_Handler();
    return;
  }

  for(uint32_t expected = 1; expected <= QUEUE_CAPACITY; expected++)
  {
    if(queue_receive(&g_data_queue, &value) != QUEUE_OK || value != expected)
    {
      Error_Handler();
      return;
    }
    irq_queue_value = value;
  }

  if(queue_receive(&g_data_queue, &value) != QUEUE_EMPTY)
  {
    Error_Handler();
    return;
  }
#else
  queue_result_t result = queue_receive_timeout(&g_data_queue, &value, 2000U);
  irq_queue_value = value;

  if (result != QUEUE_OK || irq_queue_step != 3U ||
      irq_queue_send_result != QUEUE_OK || value != 42U ||
      task_b.timeout_active != 0U)
  {
      Error_Handler();
      return;
  }
#endif

  irq_queue_step = 4;
}

static void irq_queue_starter(void *arg)
{
  (void)arg;

#if IRQ_QUEUE_TEST_FULL
  for(uint32_t value = 1; value <= QUEUE_CAPACITY; value++)
  {
    if(queue_send(&g_data_queue, value) != QUEUE_OK)
    {
      Error_Handler();
      return;
    }
  }
#else
  if (task_b.state != TASK_BLOCKED ||
      task_b.waiting_queue != &g_data_queue ||
      task_b.timeout_active == 0U)
  {
      Error_Handler();
      return;
  }
#endif

  __HAL_TIM_SET_COUNTER(&htim2, 0U);
  __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_UPDATE);

  irq_queue_step = 2;
  if(HAL_TIM_Base_Start_IT(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim != &htim2)
    {
        return;
    }

    (void)HAL_TIM_Base_Stop_IT(htim);
    irq_queue_send_result = queue_send_from_isr(&g_data_queue, 42U);
    irq_queue_step = 3U;
  #if IRQ_QUEUE_TEST_FULL
    sem_give_from_isr(&g_task_sem);
  #endif
}
#endif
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

#if MINIRTOS_TEST == TEST_REGRESSION
  task_init(&task_a, task_a_stack, STACK_WORDS, demo_producer, NULL, 1U);
  task_init(&task_b, task_b_stack, STACK_WORDS, demo_consumer, NULL, 2U);
  task_init(&task_c, task_c_stack, STACK_WORDS, demo_reporter, NULL, 1U);
#else
  task_init(&task_a, task_a_stack, STACK_WORDS, irq_queue_starter, NULL, 1U);
  task_init(&task_b, task_b_stack, STACK_WORDS, irq_queue_receiver, NULL, 2U);
#endif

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
