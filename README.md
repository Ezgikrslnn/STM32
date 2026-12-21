# nisanuruzun – STM32 projeleri (21.12.2026)

NUCLEO-F401RE (STM32F401RETx) kartlarıyla STM32CubeIDE 1.16.1'de yapılan projeler.

| Proje | Ne yapar |
|---|---|
| `LED_PA5` | Kart üstündeki yeşil LD2 LED'ini (PA5) 500 ms'de bir yakıp söndürür |
| `STM_HABERLESME` | İki kart haberleşmesi için ilk deneme (yarım kaldı) |
| `I2C_SLAVE` / `I2C_MASTER` | I2C ile LED kontrolü: master '1'/'0' gönderir, slave LED'i yakar/söndürür |
| `STM_SLAVE` / `STM_MASTER` | I2C LED haberleşmesinin elle kurulan, çalışan sürümü |
| `SICAKLIK_SLAVE` | DS18B20 sıcaklık sensörü (PB0) + trafik ışığı (yeşil <25 °C, sarı 25–40 °C, kırmızı >40 °C), I2C slave adres 0x12 |
| `SICAKLIK_MASTER` | Slave'den I2C ile sıcaklığı okur, LD2 ile durumu gösterir |

## Bağlantılar (master ↔ slave)

| Master | Slave |
|---|---|
| D15 (PB8, SCL) | D15 |
| D14 (PB9, SDA) | D14 |
| GND | GND |
| 5V | E5V (slave JP5 = E5V) |

## Sensör ve trafik ışığı (slave)

| Parça | Slave pini |
|---|---|
| DS18B20 DQ | A3 (PB0), 4,7 kΩ ile 3V3'e |
| DS18B20 VDD / GND | 3V3 / GND |
| Kırmızı / Sarı / Yeşil | D5 (PB4) / D6 (PB10) / D7 (PA8) |

Derleme çıktıları (`Debug/`) repoya eklenmedi; projeyi STM32CubeIDE'de açıp **Build** ile yeniden oluşturabilirsiniz.
