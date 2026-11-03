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
#include "cmsis_os.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "driver_uart.h"
#include "driver_oled.h"
#include "driver_active_buzzer.h"
#include "driver_key.h"
#include "driver_led.h"
#include "driver_mpu6050.h"
#include "driver_rotary_encoder.h"
#include "driver_color_led.h"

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
I2C_HandleTypeDef hi2c1;

TIM_HandleTypeDef htim2;

UART_HandleTypeDef huart1;

/* Definitions for defaultTask */
osThreadId_t defaultTaskHandle;
const osThreadAttr_t defaultTask_attributes = {
  .name = "defaultTask",
  .stack_size = 128 * 4,
  .priority = (osPriority_t) osPriorityNormal,
};
/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
static void MX_TIM2_Init(void);
static void MX_USART1_UART_Init(void);
static void InputTask(void *argument);
static void ReportTask(void *argument);
static void DownlinkTask(void *argument);
static int Downlink_ParseP(const char *line);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

extern void RotaryEncoder_IRQ_Callback(void);
typedef struct {
    int wheel;    /* 方向盘 -180 ~ 180 */
    int acc;      /* 油门   0 ~ 100    */
    int left;     /* 左转灯 0/1        */
    int right;    /* 右转灯 0/1        */
    int temp_x10; /* 板载温度 ×10（MPU6050 片内传感器，265 = 26.5℃） */
    int ir_near;  /* 倒车雷达 0/1：1 = 红外检测到障碍 */
} BoardState_t;

/* 温度初值给 250（25.0℃）：MPU6050 还没吐出第一帧时，界面上显示的是
 * 一个像样的室温，而不是 0.0℃ —— 后者一看就像"传感器挂了"。 */
static BoardState_t g_state = {0, 0, 0, 0, 250, 0};
/* ---------- USART1 接收环形缓冲 ---------- */
#define RX_RING_SIZE 128

static volatile uint8_t  g_rxRing[RX_RING_SIZE];
static volatile uint16_t g_rxHead = 0;   /* 只由中断写、任务读 */
static volatile uint16_t g_rxTail = 0;   /* 只由任务写、中断读 */
static uint8_t g_rxByte;                 /* HAL_UART_Receive_IT 的目标地址 */

/* ---------- 下行帧解析出来的整车状态 ---------- */
typedef struct {
    int left;      /* 左转向灯 0/1 */
    int right;     /* 右转向灯 0/1 */
    int low;       /* 近光     0/1 */
    int high;      /* 远光     0/1 */
    int brakeL;    /* 刹车灯   0/1 */
    int horn;      /* 喇叭     0/1（1 = 正在按住鸣笛） */
} CarLight_t;

static CarLight_t g_car = {0, 0, 0, 0, 0, 0};
SemaphoreHandle_t g_i2cMutex = NULL;
/* 最后一次收到合法 P 帧的时刻。0 表示"还没收到过" */
static volatile TickType_t g_lastPFrameTick = 0;

#define DOWNLINK_TIMEOUT_MS   1000     /* 1 秒没收到 P 帧就回安全状态 */

/* 编码器转一格，油门加多少个百分点。
 *
 * 原来写死的是 2：一格 2%，从 0 转到满油门要 50 格，差不多 2.5 圈，
 * 现场演示时手都转酸了车还在慢慢爬。现在 6%，约 17 格（不到 1 圈）到底，
 * 手感明显得多。
 *
 * 这个数只决定"人转多快给多少油"，不参与动力学计算 ——
 * 车速怎么涨由上位机 updateDynamics() 按档位/阻力/路面算，
 * 板子这边只负责把油门踏板"踩"到哪儿。
 *
 * 注意编码器是"增量式"的：Task 每 20ms 取一次计数差值，
 * 所以快速旋转时 delta 会大于 1，油门照样跟得上，不会漏格。 */
#define ACC_STEP_PER_DETENT   6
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

  /* ---- 蜂鸣器最优先关断 ----
   * 为什么抢在所有外设前面：PA8 是低电平有效，GPIO 一旦配成输出就可能响，
   * 而后面 MX_I2C1/MX_TIM2/MX_USART1 + OLED_Init() 加起来有几十毫秒。
   * 原来关断放在 OLED_Init() 之后，那几十毫秒就是"响一声"的来源。
   * 放在这里，从配好引脚到写高关断只差一条指令。 */
  ActiveBuzzer_Init();
  ActiveBuzzer_Control(0);

  MX_I2C1_Init();
  MX_TIM2_Init();
  MX_USART1_UART_Init();
  /* USER CODE BEGIN 2 */
  /* 启动串口接收中断：先收 1 个字节，收完在回调里重新武装 */
  HAL_UART_Receive_IT(&huart1, &g_rxByte, 1);
  OLED_Init();
  //ColorLED_Init();
  /* 蜂鸣器的初始化和关断已经提前到 MX_GPIO_Init() 之后，见上面 */
  Key_Init();
  Led_Init();
  MPU6050_Init();                 /* 初始化 MPU6050 寄存器 + 创建 MPU 队列 */
  RotaryEncoder_Init();          /* 创建编码器队列 */
  printf("DRV board boot, FreeRTOS ready\r\n");
  /* USER CODE END 2 */

  /* Init scheduler */
  osKernelInitialize();

  /* USER CODE BEGIN RTOS_MUTEX */
  /* add mutexes, ... */
   g_i2cMutex = xSemaphoreCreateMutex();
   configASSERT(g_i2cMutex != NULL); 
  
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  /* add queues, ... */
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* creation of defaultTask */
//  defaultTaskHandle = osThreadNew(StartDefaultTask, NULL, &defaultTask_attributes);

  /* USER CODE BEGIN RTOS_THREADS */
  /* add threads, ... */
  
  xTaskCreate(MPU6050_Task, "MpuTask",    256, NULL, 3, NULL);
  xTaskCreate(InputTask,     "InputTask",  256, NULL, 2, NULL);
  xTaskCreate(ReportTask,    "ReportTask", 256, NULL, 2, NULL);
  xTaskCreate(DownlinkTask, "Downlink", 256, NULL, 4, NULL);
  /* USER CODE END RTOS_THREADS */

  /* USER CODE BEGIN RTOS_EVENTS */
  /* add events, ... */
  /* USER CODE END RTOS_EVENTS */

  /* Start scheduler */
  osKernelStart();
  /* We should never get here as control is now taken by the scheduler */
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
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.ClockSpeed = 100000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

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
  TIM_OC_InitTypeDef sConfigOC = {0};

  /* USER CODE BEGIN TIM2_Init 1 */

  /* USER CODE END TIM2_Init 1 */
  htim2.Instance = TIM2;
  htim2.Init.Prescaler = 359;
  htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim2.Init.Period = 1999;
  htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim2, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_Init(&htim2) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigOC.OCMode = TIM_OCMODE_PWM1;
  sConfigOC.Pulse = 0;
  sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
  if (HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_2) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_TIM_PWM_ConfigChannel(&htim2, &sConfigOC, TIM_CHANNEL_3) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM2_Init 2 */

  /* USER CODE END TIM2_Init 2 */
  HAL_TIM_MspPostInit(&htim2);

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
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  /* PA8 = 有源蜂鸣器，【低电平有效】（见 driver_active_buzzer.c：
   *   Control(1) 写 RESET 才响，Control(0) 写 SET 才停）。
   *
   * ★ 这里必须写 SET（高），不能写 RESET。
   *   CubeMX 默认生成的初值是 Low，对"高电平有效"的负载才对；对着这个
   *   低有效的蜂鸣器，这一行等于"GPIO 一配好就开响"，然后要等 main 里
   *   跑到 ActiveBuzzer_Control(0) 才停 —— 表现就是"一烧录/一上电就响一声"。
   *
   *   注意：CubeMX 重新生成代码会把这一行改回 RESET，
   *   根治要去 .ioc 里把 PA8 的 GPIO output level 设成 High。
   *   硬件上再加一个 10kΩ 上拉到 3V3，连复位期间的高阻态也不会误响。 */
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_8, GPIO_PIN_SET);

  /*Configure GPIO pin : PC13 */
  GPIO_InitStruct.Pin = GPIO_PIN_13;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pin : PB14 */
  /* 板上 K1，低电平按下 → 必须上拉。注意 Key_Init() 在 main 的 USER CODE BEGIN 2
     里又配了一次 PB14，那次才是最终生效的（后配覆盖先配），两处都要是 PULLUP。 */
  GPIO_InitStruct.Pin = GPIO_PIN_14;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : PA8 */
  GPIO_InitStruct.Pin = GPIO_PIN_8;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

/* USER CODE BEGIN MX_GPIO_Init_2 */
/* ---- 编码器 PB0(S2) / PB1(Key)：普通输入 ----
 * 必须上拉：这三个信号都是"按下/导通 → 拉低"，空闲时靠上拉拉高。
 * 配 NOPULL 而板上又没外部上拉时，引脚悬空 → 读数随手指/湿度乱跳，
 * 表现为 acc 自己慢慢涨、左右转向灯自己翻。内部上拉约 40kΩ，有外部上拉时并联也无害。 */
GPIO_InitStruct.Pin=GPIO_PIN_0 | GPIO_PIN_1;
GPIO_InitStruct.Mode=GPIO_MODE_INPUT;
GPIO_InitStruct.Pull=GPIO_PULLUP;
HAL_GPIO_Init(GPIOB,&GPIO_InitStruct);

/* ---- 编码器 PB12(S1)：上升沿中断。同理必须上拉，否则中断乱进 ---- */
GPIO_InitStruct.Pin   = GPIO_PIN_12;
GPIO_InitStruct.Mode  = GPIO_MODE_IT_RISING;
GPIO_InitStruct.Pull  = GPIO_PULLUP;
HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

/* ---- 编码器中断优先级：7，不是 5 ----
 * 原因：RotaryEncoder_IRQ_Callback() 里有 mdelay(2) 做防抖，也就是【中断里忙等 2ms】。
 * 如果这里设成 5（和 USART1 同优先级），那么这 2ms 内 USART1 的接收中断进不来；
 * 115200 下 1 字节只要 87µs，2ms 能压掉 20 多个字节 → 串口 Overrun，
 * 表现是"一转旋钮，下行 P 帧就失灵"。
 * 设成 7（数值更大 = 优先级更低）→ USART1(5) 可以抢占编码器中断，串口不受影响。
 * 7 仍然 ≥ configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY(5)，将来要在这里用
 * xQueueSendFromISR 之类也合法。 */
HAL_NVIC_SetPriority(EXTI15_10_IRQn, 7, 0);
HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);

/* ---- 倒车雷达：PB13 红外避障模块 ----
 * 模块输出是"数字量"的：没遮挡时输出高，正前方有遮挡物时拉低。
 * 所以配上拉输入 —— 就算模块没插/线断了，读到的是高 = 无障碍，
 * 不会因为悬空误报。
 *
 * 放轮询里读（ReportTask 每 100ms 一次），不走 EXTI：
 * 避障是"持续状态"不是"一次性事件"，而且 100ms 的响应对倒车雷达足够了。 */
GPIO_InitStruct.Pin  = GPIO_PIN_13;
GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
GPIO_InitStruct.Pull = GPIO_PULLUP;
HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);
/* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */
/**
  * @brief  外部中断统一入口（HAL 里是 __weak 空函数，不实现就什么都不发生）
  * @note   编码器 S1 相（PB12）接了 EXTI 上升沿：
  *           PB12 上升沿 → EXTI15_10_IRQHandler → HAL_GPIO_EXTI_IRQHandler(PIN_12)
  *                       → 清 EXTI 挂起位 → 调到这里
  *         不写这个函数，RotaryEncoder_IRQ_Callback() 永远不会被调用，
  *         g_count 一直是 0 → InputTask 读到的 cnt 不变 → acc 不动（"转旋钮没反应"）。
  *
  *         按键（PB1）不受影响，因为它是 InputTask 里轮询读电平的，不靠中断。
  *         这就是"按下去 OLED 有反应、旋转没反应"的原因。
  */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == GPIO_PIN_12)
        RotaryEncoder_IRQ_Callback();
}

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    volatile uint32_t i;
    (void)xTask;
    printf("\r\n[FATAL] STACK OVERFLOW: %s\r\n", pcTaskName);
    for (;;)                                  /* PC13 快闪 5Hz，一眼看出是哪种死法 */
    {
        for (i = 0; i < 400000; i++) { }
        HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
    }
}

void vApplicationMallocFailedHook(void)
{
    volatile uint32_t i;
    printf("\r\n[FATAL] MALLOC FAILED\r\n");
    for (;;)
    {
        for (i = 0; i < 100000; i++) { }
        HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
    }
}
/* USER CODE END 4 */

/* USER CODE BEGIN Header_StartDefaultTask */
/**
  * @brief  Function implementing the defaultTask thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_StartDefaultTask */
static void InputTask(void *argument)
{
    int32_t cnt = 0, speed = 0, key = 0;
    int32_t preCnt = 0;
    int key1Prev = 0;      /* K1 上一次电平，用于检测按下沿 */
    int encKeyPrev = 0;    /* 编码器按键上一次电平 */

    for (;;)
    {
        /* 1) 读编码器累计计数，用计数差值更新油门 acc
         *
         * 顺时针 cnt 增大 → 油门加；逆时针减。
         * 每格加多少见 ACC_STEP_PER_DETENT（现在 6%）。 */
        RotaryEncoder_Read(&cnt, &speed, &key);
        int32_t delta = cnt - preCnt;
        preCnt = cnt;

        g_state.acc += (int)(delta * ACC_STEP_PER_DETENT);
        if (g_state.acc < 0)   g_state.acc = 0;
        if (g_state.acc > 100) g_state.acc = 100;

        /* 2) K1（PB14）：按下沿切换左转灯，左右互斥 */
        int key1 = Key_Read();
        if (key1 && !key1Prev)
        {
            g_state.left  = !g_state.left;
            g_state.right = 0;
        }
        key1Prev = key1;

        /* 3) 编码器按键（PB1）：按下沿切换右转灯，左右互斥 */
        int encKey = key;
        if (encKey && !encKeyPrev)
        {
            g_state.right = !g_state.right;
            g_state.left  = 0;
        }
        encKeyPrev = encKey;

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
static void ReportTask(void *argument)
{
    struct mpu6050_data mdata;
    int  angle0 = 0;      /* 上电平放时的基准角 */
    int  baseSet = 0;     /* 基准角是否已经记录 */
    char line[17]; // —— 3-C 不刷 OLED 用不到；3-D 恢复 OLED 时把这行注释打开 */

    xSemaphoreTake(g_i2cMutex, portMAX_DELAY);
    OLED_Clear();
    OLED_PrintString(0, 0, "DRV Board 3-C");
    xSemaphoreGive(g_i2cMutex);


    for (;;)
    {
        /* 非阻塞取最新倾角；队列空就沿用上一次的 g_state.wheel */
        if (xQueueReceive(GetQueueMPU6050(), &mdata, 0) == pdPASS)
        {
            /* 温度跟倾角是同一个队列下来的，顺手接住 ——
             * MPU6050 驱动里已经做好 500ms 分频，这里不用再管节奏。 */
            g_state.temp_x10 = (int)mdata.temp_x10;

            if (!baseSet)
            {
                angle0  = mdata.angle;
                baseSet = 1;
            }

            int rel = mdata.angle - angle0;     /* 相对平放基准的倾角 */

            if (rel > -8 && rel < 8)            /* 8° 死区：轻微晃动不归零抖动 */
            {
                g_state.wheel = 0;
            }
            else
            {
                g_state.wheel = rel * 4;        /* 倾角 ×4 映射到方向盘角度 */
                if (g_state.wheel < -180) g_state.wheel = -180;
                if (g_state.wheel >  180) g_state.wheel =  180;
            }
        }

        /* ---- 倒车雷达：PB13 红外避障，低电平 = 正前方有遮挡 ---- */
        g_state.ir_near = (HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_13) == GPIO_PIN_RESET) ? 1 : 0;

        /* ---- 刷 OLED：全程在 I2C 互斥量内 ----
         * ★ 不要调 OLED_ClearLine！
         *   "W:%4d A:%3d" 是【定宽】格式：W: + 4 位 + " A:" + 3 位 = 永远 12 个字符，
         *   定宽就意味着新值一定能把旧值完整盖掉，不需要先清。
         *   先清再写（清→黑一下→写）每 100ms 一次，肉眼看到的就是"屏幕一直在闪"。
         *   下面两行 L / R 同理：写空格就是擦除。
         */
        xSemaphoreTake(g_i2cMutex, portMAX_DELAY);
        {
            snprintf(line, sizeof(line), "W:%4d A:%3d", g_state.wheel, g_state.acc);
            OLED_PrintString(0, 2, line);

            OLED_PrintString(0, 4, g_state.left  ? "L" : " ");
            OLED_PrintString(8, 4, g_state.right ? "R" : " ");

            /* 温度同样要定宽："26.5" 和 "9.5" 长度不同，
             * 用 %2d 补一位空格，新旧值才能互相完整覆盖。 */
            snprintf(line, sizeof(line), "T:%2d.%dC",
                     g_state.temp_x10 / 10, g_state.temp_x10 % 10);
            OLED_PrintString(0, 6, line);

            OLED_PrintString(64, 6, g_state.ir_near ? "IR!" : "IR ");
        }
        xSemaphoreGive(g_i2cMutex);

        /* 上行车报：B,wheel,acc,left,right,temp_x10,ir_near
         *
         * 后两个字段是后加的。Qt 端 parseLine 同时接受 5 段（老固件）和
         * 7 段（本固件）—— 串口协议是"按位置"的，加字段只能往末尾追加，
         * 中间插一个就会让老上位机把温度当成左转向灯。 */
		printf("B,%d,%d,%d,%d,%d,%d\r\n",
               g_state.wheel, g_state.acc, g_state.left, g_state.right,
               g_state.temp_x10, g_state.ir_near);

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
static void DownlinkTask(void *argument)
{
    char line[32];
    int  len = 0;
    int  tick = 0;
    int  preTurn = 0;
    int  beepTicks = 0;
    uint32_t lastColor = 0xFFFFFFFF;   /* 故意设成非法值，保证第一帧会刷一次 */
    int  buzzerOn = 0;                 /* 蜂鸣器当前状态，用于"只在变化时才写" */

    for (;;)
    {
		 /* ---- 0) 看护：1 秒没收到 P 帧，全部灯光回安全状态 ---- */
        if (g_lastPFrameTick != 0 &&
            (xTaskGetTickCount() - g_lastPFrameTick) > pdMS_TO_TICKS(DOWNLINK_TIMEOUT_MS))
        {
            g_car.left = g_car.right = 0;
            g_car.low  = g_car.high  = 0;
            g_car.brakeL = 0;
            /* 喇叭也要一起停：上位机崩了/线拔了如果还保持 horn=1，
             * 蜂鸣器会一直叫到断电，演示现场非常尴尬。 */
            g_car.horn   = 0;
            g_lastPFrameTick = 0;      /* 置 0 表示"已经回安全态"，只执行一次 */
        }
        /* ---- 1) 把环形缓冲里的字节全部取出来，按 \n 分帧 ---- */
        while (g_rxTail != g_rxHead)
        {
            char c = (char)g_rxRing[g_rxTail];
            g_rxTail = (g_rxTail + 1) % RX_RING_SIZE;

            if (c == '\n')
            {
                line[len] = '\0';
                if (len > 0 && line[len - 1] == '\r')
                    line[len - 1] = '\0';
                if (line[0] == 'P')
                    Downlink_ParseP(line);
                len = 0;
            }
            else if (len < (int)sizeof(line) - 1)
            {
                line[len++] = c;
            }
            else
            {
                len = 0;              /* 超长行直接丢弃，防止缓冲区溢出 */
            }
        }

        /* ---- 2) 2Hz 闪烁相位：10ms × 25 = 250ms 半个周期 ---- */
        tick++;
        int blinkOn = (tick / 25) & 1;

        /* ---- 3) 算颜色：优先级 刹车 > 转向 > 灯光 > 灭 ---- */
        uint32_t color = 0;
        if (g_car.brakeL)
            color = 0xFF0000;                       /* 红常亮 */
        else if (g_car.left || g_car.right)
            color = blinkOn ? 0x00FF00 : 0x000000;  /* 绿闪 */
        else if (g_car.low || g_car.high)
            color = 0xFFFFFF;                       /* 白常亮 */

        /* 只有颜色变了才真正写 PWM。
         * ColorLED_Set 内部是 Stop→ConfigChannel→Start，很重，别每 10ms 调一次 */
        if (color != lastColor)
        {
            ColorLED_Set(color);
            lastColor = color;
        }

        /* ---- 4) 蜂鸣器：喇叭按住长鸣；转向灯点亮瞬间"滴"50ms ----
         * 优先级：喇叭 > 转向提示音。
         * 按着喇叭时必须把 beepTicks 清零，否则会出现"喇叭响 50ms 后被
         * 转向提示音的计时逻辑关掉"的怪现象。 */
        int turn = g_car.left || g_car.right;
        if (turn && !preTurn)
            beepTicks = 5;              /* 5 × 10ms = 50ms */
        preTurn = turn;

        if (g_car.horn)
            beepTicks = 0;              /* 喇叭优先，取消提示音计时 */
        else if (beepTicks > 0)
            beepTicks--;

        int wantBeep = (g_car.horn || beepTicks > 0) ? 1 : 0;
        if (wantBeep != buzzerOn)       /* 只在状态翻转时写 GPIO，别每 10ms 写一次 */
        {
            ActiveBuzzer_Control(wantBeep);
            buzzerOn = wantBeep;
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
static int Downlink_ParseP(const char *line)
{
    int l = 0, r = 0, lo = 0, hi = 0, bl = 0, horn = 0;

    /* 格式：P,left,right,low,high,brakeL[,horn]
     *
     * horn 是后加的，所以先按 6 段解析，失败再退回 5 段（horn=0）。
     * 这样老上位机（只发 5 段）照样能用，只是按不响喇叭；
     * 反过来新上位机配老固件也行 —— 老固件 sscanf 只要前 5 个 %d 成功
     * 就返回 5，多出来的 ",1" 被忽略，不会解析失败。 */
    int n = sscanf(line, "P,%d,%d,%d,%d,%d,%d", &l, &r, &lo, &hi, &bl, &horn);
    if (n != 6)
    {
        horn = 0;
        n = sscanf(line, "P,%d,%d,%d,%d,%d", &l, &r, &lo, &hi, &bl);
        if (n != 5)
            return -1;                  /* 字段数不对，整帧丢弃 */
    }

    g_car.left   = l ? 1 : 0;
    g_car.right  = r ? 1 : 0;
    g_car.low    = lo ? 1 : 0;
    g_car.high   = hi ? 1 : 0;
    g_car.brakeL = bl ? 1 : 0;
    g_car.horn   = horn ? 1 : 0;
	g_lastPFrameTick = xTaskGetTickCount();   /* 由 DownlinkTask 调用，不在中断里，安全 */
    return 0;
}
/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM4 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM4) {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */

  /* USER CODE END Callback 1 */
}
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1)
    {
        uint16_t next = (g_rxHead + 1) % RX_RING_SIZE;

        if (next != g_rxTail)          /* 缓冲没满才写；满了丢新字节，不覆盖未读数据 */
        {
            g_rxRing[g_rxHead] = g_rxByte;
            g_rxHead = next;
        }

        /* ★ 必须重新武装，否则只能收到第一个字节 */
        HAL_UART_Receive_IT(&huart1, &g_rxByte, 1);
    }
}
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1)
    {
        __HAL_UART_CLEAR_OREFLAG(huart);   /* 清溢出标志 */
        HAL_UART_Receive_IT(&huart1, &g_rxByte, 1);   /* 重新武装 */
    }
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

#ifdef  USE_FULL_ASSERT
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
