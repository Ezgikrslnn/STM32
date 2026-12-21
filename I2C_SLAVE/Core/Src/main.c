/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : I2C SLAVE (adres 0x12) + DS18B20 sicaklik sensoru
  *                   - DS18B20 (PB0) her ~1 saniyede bir okunur
  *                   - Master YAZARSA: '1' = LED yak, '0' = LED sondur
  *                   - Master OKURSA : 3 bayt gonderilir
  *                       [0] sicaklik x100 dusuk bayt
  *                       [1] sicaklik x100 yuksek bayt  (int16, ornek 2537 = 25.37 C)
  *                       [2] 1 = sensor okundu, 0 = sensor yok/hata
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* IOC'de PA5'e "LED" etiketi verilmediyse diye yedek tanim */
#ifndef LED_Pin
#define LED_Pin       GPIO_PIN_5
#define LED_GPIO_Port GPIOA
#endif

/* DS18B20 veri pini: PB0 (Arduino A3) */
#define OW_PORT GPIOB
#define OW_PIN  GPIO_PIN_0
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

/* USER CODE BEGIN PV */
volatile uint8_t i2c_rx;              /* master'dan gelen bayt          */
volatile uint8_t komut = 0;           /* son komut ('1' / '0')          */
volatile uint8_t yeni_komut = 0;      /* yeni komut geldi mi?           */
volatile int16_t sicaklik_x100 = 0;   /* 25.37 C -> 2537                */
volatile uint8_t sensor_ok = 0;       /* 1 = son okuma basarili         */
uint8_t i2c_tx[3];                    /* master okursa gonderilecekler  */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* ---------------- Mikrosaniye gecikme (DWT sayaci) ---------------- */
static void DWT_Delay_Init(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static void delay_us(uint32_t us)
{
  uint32_t cycles = (SystemCoreClock / 1000000U) * us;
  uint32_t start = DWT->CYCCNT;
  while ((DWT->CYCCNT - start) < cycles) { }
}

/* ---------------- DS18B20 (1-Wire) ----------------
   Zamanlama hassas oldugu icin her bit sirasinda kesmeler kisa sure kapatilir.
   I2C bu sirada saat germe (clock stretching) ile bekler. */
static uint8_t DS18B20_Reset(void)
{
  uint8_t presence;
  HAL_GPIO_WritePin(OW_PORT, OW_PIN, GPIO_PIN_RESET);
  delay_us(480);
  __disable_irq();
  HAL_GPIO_WritePin(OW_PORT, OW_PIN, GPIO_PIN_SET);
  delay_us(70);
  presence = (HAL_GPIO_ReadPin(OW_PORT, OW_PIN) == GPIO_PIN_RESET);
  __enable_irq();
  delay_us(410);
  return presence;
}

static void DS18B20_WriteBit(uint8_t bit)
{
  __disable_irq();
  HAL_GPIO_WritePin(OW_PORT, OW_PIN, GPIO_PIN_RESET);
  if (bit)
  {
    delay_us(6);
    HAL_GPIO_WritePin(OW_PORT, OW_PIN, GPIO_PIN_SET);
    __enable_irq();
    delay_us(64);
  }
  else
  {
    delay_us(60);
    HAL_GPIO_WritePin(OW_PORT, OW_PIN, GPIO_PIN_SET);
    __enable_irq();
    delay_us(10);
  }
}

static uint8_t DS18B20_ReadBit(void)
{
  uint8_t bit;
  __disable_irq();
  HAL_GPIO_WritePin(OW_PORT, OW_PIN, GPIO_PIN_RESET);
  delay_us(3);
  HAL_GPIO_WritePin(OW_PORT, OW_PIN, GPIO_PIN_SET);
  delay_us(10);
  bit = (HAL_GPIO_ReadPin(OW_PORT, OW_PIN) == GPIO_PIN_SET);
  __enable_irq();
  delay_us(50);
  return bit;
}

static void DS18B20_WriteByte(uint8_t data)
{
  for (uint8_t i = 0; i < 8; i++)
  {
    DS18B20_WriteBit(data & 0x01);
    data >>= 1;
  }
}

static uint8_t DS18B20_ReadByte(void)
{
  uint8_t data = 0;
  for (uint8_t i = 0; i < 8; i++)
  {
    if (DS18B20_ReadBit()) data |= (1U << i);
  }
  return data;
}

/* ---------------- I2C slave kesme fonksiyonlari ---------------- */
/* Master adresimizi (0x12) cagirinca calisir */
void HAL_I2C_AddrCallback(I2C_HandleTypeDef *hi2c, uint8_t TransferDirection, uint16_t AddrMatchCode)
{
  if (TransferDirection == I2C_DIRECTION_TRANSMIT)
  {
    /* Master YAZIYOR -> 1 bayt komut al */
    HAL_I2C_Slave_Seq_Receive_IT(hi2c, (uint8_t *)&i2c_rx, 1, I2C_FIRST_AND_LAST_FRAME);
  }
  else
  {
    /* Master OKUYOR -> son sicakligi gonder */
    int16_t t = sicaklik_x100;
    i2c_tx[0] = (uint8_t)((uint16_t)t & 0xFF);
    i2c_tx[1] = (uint8_t)((uint16_t)t >> 8);
    i2c_tx[2] = sensor_ok;
    HAL_I2C_Slave_Seq_Transmit_IT(hi2c, i2c_tx, 3, I2C_FIRST_AND_LAST_FRAME);
  }
}

/* Komut bayti alindi */
void HAL_I2C_SlaveRxCpltCallback(I2C_HandleTypeDef *hi2c)
{
  komut = i2c_rx;
  yeni_komut = 1;
}

/* Bir haberlesme bitti -> tekrar dinlemeye basla */
void HAL_I2C_ListenCpltCallback(I2C_HandleTypeDef *hi2c)
{
  HAL_I2C_EnableListen_IT(hi2c);
}

/* Hata olursa (ornegin master son bayti NACK'lerse) tekrar dinle */
void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *hi2c)
{
  HAL_I2C_EnableListen_IT(hi2c);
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
  MX_I2C1_Init();
  /* USER CODE BEGIN 2 */
  DWT_Delay_Init();
  HAL_I2C_EnableListen_IT(&hi2c1);     /* adresimizi kesmeyle dinlemeye basla */
  uint8_t  asama = 0;                  /* 0: olcum baslat, 1: sonucu oku, 2: hata sonrasi bekle */
  uint32_t t0 = HAL_GetTick();
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* 1) Master'dan LED komutu geldiyse uygula */
    if (yeni_komut)
    {
      yeni_komut = 0;
      if (komut == '1') HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, GPIO_PIN_SET);
      if (komut == '0') HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, GPIO_PIN_RESET);
    }

    /* 2) DS18B20 olcumu (beklemeden calisan adimlar) */
    if (asama == 0)
    {
      if (DS18B20_Reset())
      {
        DS18B20_WriteByte(0xCC);   /* Skip ROM          */
        DS18B20_WriteByte(0x44);   /* Olcumu baslat     */
        asama = 1;
      }
      else
      {
        sensor_ok = 0;             /* sensor cevap vermedi */
        asama = 2;
      }
      t0 = HAL_GetTick();
    }
    else if (asama == 1 && HAL_GetTick() - t0 >= 750)   /* olcum 750 ms surer */
    {
      if (DS18B20_Reset())
      {
        DS18B20_WriteByte(0xCC);   /* Skip ROM          */
        DS18B20_WriteByte(0xBE);   /* Scratchpad oku    */
        uint8_t lsb = DS18B20_ReadByte();
        uint8_t msb = DS18B20_ReadByte();
        int16_t raw = (int16_t)(((uint16_t)msb << 8) | lsb);
        sicaklik_x100 = (int16_t)(((int32_t)raw * 625) / 100);
        sensor_ok = 1;
      }
      else
      {
        sensor_ok = 0;
      }
      asama = 0;
    }
    else if (asama == 2 && HAL_GetTick() - t0 >= 1000)  /* sensor yoksa 1 sn sonra tekrar dene */
    {
      asama = 0;
    }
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

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE2);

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
  * @brief I2C1 Initialization Function (slave, adres 0x12 -> 36)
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
  hi2c1.Init.OwnAddress1 = 36;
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
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(LED_GPIO_Port, LED_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0, GPIO_PIN_SET);

  /*Configure GPIO pin : LED_Pin */
  GPIO_InitStruct.Pin = LED_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LED_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : PB0 (DS18B20 veri, open drain) */
  GPIO_InitStruct.Pin = GPIO_PIN_0;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_OD;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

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
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}

#ifdef  USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
