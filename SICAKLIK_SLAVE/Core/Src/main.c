/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : I2C SLAVE (adres 0x12) + DS18B20 + trafik isigi
  *                   - DS18B20 (PB0) saniyede bir okunur, HAL_Delay YOK
  *                   - Yesil : 25 C alti
  *                     Sari  : 25 - 40 C
  *                     Kirmizi: 40 C ustu
  *                     Sensor yoksa: sari yanip soner
  *                   - Master OKURSA 3 bayt gonderilir:
  *                       [0] sicaklik x100 dusuk bayt
  *                       [1] sicaklik x100 yuksek bayt (int16, 2537 = 25.37 C)
  *                       [2] 1 = sensor okundu, 0 = sensor yok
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
#define ESIK_SARI     2500   /* 25.00 C ve ustu -> sari    */
#define ESIK_KIRMIZI  4000   /* 40.00 C ustu    -> kirmizi */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
I2C_HandleTypeDef hi2c1;

/* USER CODE BEGIN PV */
volatile uint8_t i2c_rx;              /* master yazarsa gelen bayt (kullanilmiyor) */
volatile int16_t sicaklik_x100 = 0;   /* 25.37 C -> 2537                          */
volatile uint8_t sensor_ok = 0;       /* 1 = son okuma basarili                    */
uint8_t i2c_tx[3];                    /* master okursa gonderilecekler             */
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_I2C1_Init(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* ---------------- Mikrosaniye sayaci (DWT) ---------------- */
static void DWT_Init(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

/* Sadece 1-Wire bit zamanlamasi icin (protokol geregi, birkac mikrosaniye) */
static void us_bekle(uint32_t us)
{
  uint32_t cycles = (SystemCoreClock / 1000000U) * us;
  uint32_t start = DWT->CYCCNT;
  while ((DWT->CYCCNT - start) < cycles) { }
}

/* ---------------- DS18B20 (1-Wire) ---------------- */
#define OW_LOW()   HAL_GPIO_WritePin(DS18B20_GPIO_Port, DS18B20_Pin, GPIO_PIN_RESET)
#define OW_HIGH()  HAL_GPIO_WritePin(DS18B20_GPIO_Port, DS18B20_Pin, GPIO_PIN_SET)
#define OW_READ()  HAL_GPIO_ReadPin(DS18B20_GPIO_Port, DS18B20_Pin)

static uint8_t OW_Reset(void)
{
  uint8_t var;
  OW_LOW();
  us_bekle(480);
  __disable_irq();
  OW_HIGH();
  us_bekle(70);
  var = (OW_READ() == GPIO_PIN_RESET);   /* sensor hatti LOW'a cektiyse var */
  __enable_irq();
  us_bekle(410);
  return var;
}

static void OW_WriteBit(uint8_t bit)
{
  __disable_irq();
  OW_LOW();
  if (bit) { us_bekle(6);  OW_HIGH(); __enable_irq(); us_bekle(64); }
  else     { us_bekle(60); OW_HIGH(); __enable_irq(); us_bekle(10); }
}

static uint8_t OW_ReadBit(void)
{
  uint8_t bit;
  __disable_irq();
  OW_LOW();
  us_bekle(3);
  OW_HIGH();
  us_bekle(10);
  bit = (OW_READ() == GPIO_PIN_SET);
  __enable_irq();
  us_bekle(50);
  return bit;
}

static void OW_WriteByte(uint8_t data)
{
  for (uint8_t i = 0; i < 8; i++) { OW_WriteBit(data & 0x01); data >>= 1; }
}

static uint8_t OW_ReadByte(void)
{
  uint8_t data = 0;
  for (uint8_t i = 0; i < 8; i++) { if (OW_ReadBit()) data |= (1U << i); }
  return data;
}

/* ---------------- Trafik isigi ---------------- */
static void Isik(uint8_t r, uint8_t y, uint8_t g)
{
  HAL_GPIO_WritePin(LED_R_GPIO_Port, LED_R_Pin, r ? GPIO_PIN_SET : GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED_Y_GPIO_Port, LED_Y_Pin, y ? GPIO_PIN_SET : GPIO_PIN_RESET);
  HAL_GPIO_WritePin(LED_G_GPIO_Port, LED_G_Pin, g ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* ---------------- I2C slave kesmeleri ---------------- */
/* Master adresimizi (0x12) cagirdi */
void HAL_I2C_AddrCallback(I2C_HandleTypeDef *hi2c, uint8_t TransferDirection, uint16_t AddrMatchCode)
{
  if (TransferDirection == I2C_DIRECTION_TRANSMIT)
  {
    /* Master YAZIYOR: 1 bayt al (eski master '1'/'0' gonderirse hata vermesin diye) */
    HAL_I2C_Slave_Seq_Receive_IT(hi2c, (uint8_t *)&i2c_rx, 1, I2C_FIRST_AND_LAST_FRAME);
  }
  else
  {
    /* Master OKUYOR: son sicakligi gonder */
    int16_t t = sicaklik_x100;
    i2c_tx[0] = (uint8_t)((uint16_t)t & 0xFF);
    i2c_tx[1] = (uint8_t)((uint16_t)t >> 8);
    i2c_tx[2] = sensor_ok;
    HAL_I2C_Slave_Seq_Transmit_IT(hi2c, i2c_tx, 3, I2C_FIRST_AND_LAST_FRAME);
  }
}

/* Haberlesme bitti -> tekrar dinle */
void HAL_I2C_ListenCpltCallback(I2C_HandleTypeDef *hi2c)
{
  HAL_I2C_EnableListen_IT(hi2c);
}

/* Hata (or. master son bayti NACK'ledi) -> tekrar dinle */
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
  DWT_Init();
  HAL_I2C_EnableListen_IT(&hi2c1);   /* I2C adresimizi kesmeyle dinle */

  uint8_t  asama = 0;                /* 0: olcum baslat  1: sonucu oku  2: sensor yok, bekle */
  uint32_t t_olcum = HAL_GetTick();
  uint32_t t_blink = HAL_GetTick();
  uint8_t  blink = 0;
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    uint32_t simdi = HAL_GetTick();

    /* ---- 1) DS18B20: bekleme yok, zamana bakarak adim adim ---- */
    if (asama == 0)                                   /* olcumu baslat */
    {
      if (OW_Reset())
      {
        OW_WriteByte(0xCC);                           /* Skip ROM      */
        OW_WriteByte(0x44);                           /* Convert T     */
        asama = 1;
      }
      else
      {
        sensor_ok = 0;
        asama = 2;
      }
      t_olcum = simdi;
    }
    else if (asama == 1 && (simdi - t_olcum) >= 750)  /* olcum hazir mi? */
    {
      if (OW_Reset())
      {
        OW_WriteByte(0xCC);                           /* Skip ROM        */
        OW_WriteByte(0xBE);                           /* Read Scratchpad */
        uint8_t lsb = OW_ReadByte();
        uint8_t msb = OW_ReadByte();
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
    else if (asama == 2 && (simdi - t_olcum) >= 1000) /* sensor yoksa 1 sn sonra tekrar dene */
    {
      asama = 0;
    }

    /* ---- 2) Trafik isigi ---- */
    if (sensor_ok)
    {
      int16_t t = sicaklik_x100;
      if (t > ESIK_KIRMIZI)       Isik(1, 0, 0);      /* 40 C ustu   -> kirmizi */
      else if (t >= ESIK_SARI)    Isik(0, 1, 0);      /* 25 - 40 C   -> sari    */
      else                        Isik(0, 0, 1);      /* 25 C alti   -> yesil   */
    }
    else
    {
      /* sensor yok/hata: sari yanip soner (HAL_Delay yok) */
      if (simdi - t_blink >= 300)
      {
        t_blink = simdi;
        blink = !blink;
        Isik(0, blink, 0);
      }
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
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(DS18B20_GPIO_Port, DS18B20_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, LED_Y_Pin|LED_R_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(LED_G_GPIO_Port, LED_G_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin : DS18B20_Pin */
  GPIO_InitStruct.Pin = DS18B20_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_OD;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(DS18B20_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : LED_Y_Pin LED_R_Pin */
  GPIO_InitStruct.Pin = LED_Y_Pin|LED_R_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : LED_G_Pin */
  GPIO_InitStruct.Pin = LED_G_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(LED_G_GPIO_Port, &GPIO_InitStruct);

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
