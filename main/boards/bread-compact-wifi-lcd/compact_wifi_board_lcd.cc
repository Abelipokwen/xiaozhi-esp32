#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/lcd_display.h"
#include "system_reset.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "mcp_server.h"
#include "lamp_controller.h"
#include "led/single_led.h"
#include <esp_lcd_ili9341.h>

#include <esp_log.h>
#include <driver/i2c_master.h>
#include <esp_lcd_panel_vendor.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <driver/spi_common.h>
#include <driver/uart.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstring>

#if defined(LCD_TYPE_ILI9341_SERIAL)
#include "esp_lcd_ili9341.h"
#endif

#if defined(LCD_TYPE_GC9A01_SERIAL)
#include "esp_lcd_gc9a01.h"
static const gc9a01_lcd_init_cmd_t gc9107_lcd_init_cmds[] = {
    {0xfe, (uint8_t[]){0x00}, 0, 0},
    {0xef, (uint8_t[]){0x00}, 0, 0},
    {0xb0, (uint8_t[]){0xc0}, 1, 0},
    {0xb1, (uint8_t[]){0x80}, 1, 0},
    {0xb2, (uint8_t[]){0x27}, 1, 0},
    {0xb3, (uint8_t[]){0x13}, 1, 0},
    {0xb6, (uint8_t[]){0x19}, 1, 0},
    {0xb7, (uint8_t[]){0x05}, 1, 0},
    {0xac, (uint8_t[]){0xc8}, 1, 0},
    {0xab, (uint8_t[]){0x0f}, 1, 0},
    {0x3a, (uint8_t[]){0x05}, 1, 0},
    {0xb4, (uint8_t[]){0x04}, 1, 0},
    {0xa8, (uint8_t[]){0x08}, 1, 0},
    {0xb8, (uint8_t[]){0x08}, 1, 0},
    {0xea, (uint8_t[]){0x02}, 1, 0},
    {0xe8, (uint8_t[]){0x2A}, 1, 0},
    {0xe9, (uint8_t[]){0x47}, 1, 0},
    {0xe7, (uint8_t[]){0x5f}, 1, 0},
    {0xc6, (uint8_t[]){0x21}, 1, 0},
    {0xc7, (uint8_t[]){0x15}, 1, 0},
    {0xf0,
    (uint8_t[]){0x1D, 0x38, 0x09, 0x4D, 0x92, 0x2F, 0x35, 0x52, 0x1E, 0x0C,
                0x04, 0x12, 0x14, 0x1f},
    14, 0},
    {0xf1,
    (uint8_t[]){0x16, 0x40, 0x1C, 0x54, 0xA9, 0x2D, 0x2E, 0x56, 0x10, 0x0D,
                0x0C, 0x1A, 0x14, 0x1E},
    14, 0},
    {0xf4, (uint8_t[]){0x00, 0x00, 0xFF}, 3, 0},
    {0xba, (uint8_t[]){0xFF, 0xFF}, 2, 0},
};
#endif
 
#define TAG "CompactWifiBoardLCD"

class CompactWifiBoardLCD : public WifiBoard {
private:
    Button boot_button_;
    LcdDisplay* display_;

        static void UartRxTask(void* arg) {
        std::string penimbal = "";
        uint8_t bait;
        DeviceState statusTerakhir = kDeviceStateUnknown;

        while (true) {
            auto& app = Application::GetInstance();
            DeviceState statusSemasa = app.GetDeviceState();
            
            // Letakkan di dalam gelung while (1) pada UartRxTask (compact_wifi_board_lcd.cc):
            static TickType_t masa_akhir_jam = 0;
            if ((xTaskGetTickCount() - masa_akhir_jam) > pdMS_TO_TICKS(15000)) {
                masa_akhir_jam = xTaskGetTickCount();
                time_t sekarang;
                struct tm info_masa;
                time(&sekarang);
                localtime_r(&sekarang, &info_masa); // Terus guna waktu tempatan sistem XiaoZhi (07:18)!
            
                if (info_masa.tm_year + 1900 >= 2025) {
                    char buf_jam[16];
                    snprintf(buf_jam, sizeof(buf_jam), "TIME:%02d:%02d\n", info_masa.tm_hour, info_masa.tm_min);
                    uart_write_bytes(UART_NUM_1, buf_jam, strlen(buf_jam));
                }
            }


            // 1. Jika status AI berubah (cth: Standby <-> Listening <-> Speaking), hantar ke ESP32 Utama!
            if (statusSemasa != statusTerakhir) {
                statusTerakhir = statusSemasa;
                const char* teksStatus = nullptr;

                if (statusSemasa == kDeviceStateIdle) {
                    teksStatus = "STATE:IDLE\n";
                } else if (statusSemasa == kDeviceStateListening) {
                    teksStatus = "STATE:LISTENING\n";
                } else if (statusSemasa == kDeviceStateSpeaking) {
                    teksStatus = "STATE:SPEAKING\n";
                }

                if (teksStatus != nullptr) {
                    uart_write_bytes(UART_NUM_1, teksStatus, strlen(teksStatus));
                }
            }

            // 2. Baca arahan masuk daripada ESP32 Utama (Pin 21 RX)
            int len = uart_read_bytes(UART_NUM_1, &bait, 1, pdMS_TO_TICKS(50));
            if (len > 0) {
                if (bait == '\n' || bait == '\r') {
                    if (!penimbal.empty()) {
                       size_t pos = penimbal.find("AI:");
                        if (pos != std::string::npos) {
                            std::string arahan = penimbal.substr(pos + 3);
                            if (!arahan.empty() && app.GetDeviceState() != kDeviceStateSpeaking) {
                                app.Schedule([&app, arahan]() {
                                    app.WakeWordInvoke(arahan);
                                });
                            }
                        }
                        // BETUL: Jadualkan ToggleChatState ke main loop supaya mikrofon benar-benar aktif!
                        else if (penimbal.find("DENGAR") != std::string::npos) {
                            if (app.GetDeviceState() == kDeviceStateIdle) {
                                app.Schedule([&app]() {
                                    app.ToggleChatState();
                                });
                            }
                        }





                        penimbal.clear();
                    }
                } else {
                    penimbal += (char)bait;
                    if (penimbal.length() > 250) penimbal.clear();
                }
            }
        }
    }








    void InitializeUart() {
        uart_config_t uart_config = {
            .baud_rate = 9600,
            .data_bits = UART_DATA_8_BITS,
            .parity    = UART_PARITY_DISABLE,
            .stop_bits = UART_STOP_BITS_1,
            .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
            .source_clk = UART_SCLK_DEFAULT,
        };
        uart_driver_install(UART_NUM_1, 1024, 0, 0, NULL, 0);
        uart_param_config(UART_NUM_1, &uart_config);
        // Pin 17 = TX (keluar ke ESP32 Utama), Pin 21 = RX (masuk dari Pin 19 ESP32 Utama)
        uart_set_pin(UART_NUM_1, GPIO_NUM_17, GPIO_NUM_21, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);

        xTaskCreate(UartRxTask, "uart_rx_task", 4096, NULL, 5, NULL);
    }


    void InitializeSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.mosi_io_num = DISPLAY_MOSI_PIN;
        buscfg.miso_io_num = GPIO_NUM_NC;
        buscfg.sclk_io_num = DISPLAY_CLK_PIN;
        buscfg.quadwp_io_num = GPIO_NUM_NC;
        buscfg.quadhd_io_num = GPIO_NUM_NC;
        buscfg.max_transfer_sz = DISPLAY_WIDTH * DISPLAY_HEIGHT * sizeof(uint16_t);
        ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

    void InitializeLcdDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t panel = nullptr;
        ESP_LOGD(TAG, "Install panel IO");
        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = DISPLAY_CS_PIN;
        io_config.dc_gpio_num = DISPLAY_DC_PIN;
        io_config.spi_mode = DISPLAY_SPI_MODE;
        io_config.pclk_hz = 40 * 1000 * 1000;
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI3_HOST, &io_config, &panel_io));

        ESP_LOGD(TAG, "Install LCD driver");
        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = DISPLAY_RST_PIN;
        panel_config.rgb_ele_order = DISPLAY_RGB_ORDER;
        panel_config.bits_per_pixel = 16;
#if defined(LCD_TYPE_ILI9341_SERIAL)
        ESP_ERROR_CHECK(esp_lcd_new_panel_ili9341(panel_io, &panel_config, &panel));
#elif defined(LCD_TYPE_GC9A01_SERIAL)
        ESP_ERROR_CHECK(esp_lcd_new_panel_gc9a01(panel_io, &panel_config, &panel));
        gc9a01_vendor_config_t gc9107_vendor_config = {
            .init_cmds = gc9107_lcd_init_cmds,
            .init_cmds_size = sizeof(gc9107_lcd_init_cmds) / sizeof(gc9a01_lcd_init_cmd_t),
        };        
#else
        ESP_ERROR_CHECK(esp_lcd_new_panel_ili9341(panel_io, &panel_config, &panel));
#endif
        
        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);
#ifdef LCD_TYPE_GC9A01_SERIAL
        panel_config.vendor_config = &gc9107_vendor_config;
#endif
        display_ = new SpiLcdDisplay(panel_io, panel,
                                    DISPLAY_WIDTH, DISPLAY_HEIGHT, DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
    }

    void InitializeTools() {
        static LampController lamp(LAMP_GPIO);

        auto& mcp_server = McpServer::GetInstance();
            mcp_server.AddTool("self.robot.action",
            "Gerakkan robot dengan aksi (cth: lambai, angguk, gembira, angkat_tangan) dan tahap kekuatan/ketinggian dari 10 hingga 100",
            PropertyList({
                Property("aksi", kPropertyTypeString),
                Property("tahap", kPropertyTypeInteger, 50) // Nilai lalai 50 jika AI tidak nyatakan
            }),
            [](const PropertyList& properties) -> ReturnValue {
                std::string aksi = properties["aksi"].value<std::string>();
                int tahap = properties["tahap"].value<int>();
                std::string mesej = "EMO:" + aksi + ":" + std::to_string(tahap) + "\n";
                uart_write_bytes(UART_NUM_1, mesej.c_str(), mesej.length());
                return true;
            });

    }

public:
    CompactWifiBoardLCD() :
        boot_button_(BOOT_BUTTON_GPIO) {
        InitializeUart();
        InitializeSpi();
        InitializeLcdDisplay();
        InitializeButtons();
        InitializeTools();
        if (DISPLAY_BACKLIGHT_PIN != GPIO_NUM_NC) {
            GetBacklight()->RestoreBrightness();
        }
    }

    virtual Led* GetLed() override {
        static SingleLed led(BUILTIN_LED_GPIO);
        return &led;
    }

    virtual AudioCodec* GetAudioCodec() override {
#ifdef AUDIO_I2S_METHOD_SIMPLEX
        static NoAudioCodecSimplex audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK, AUDIO_I2S_SPK_GPIO_LRCK, AUDIO_I2S_SPK_GPIO_DOUT, AUDIO_I2S_MIC_GPIO_SCK, AUDIO_I2S_MIC_GPIO_WS, AUDIO_I2S_MIC_GPIO_DIN);
#else
        static NoAudioCodecDuplex audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_GPIO_BCLK, AUDIO_I2S_GPIO_WS, AUDIO_I2S_GPIO_DOUT, AUDIO_I2S_GPIO_DIN);
#endif
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual Backlight* GetBacklight() override {
        if (DISPLAY_BACKLIGHT_PIN != GPIO_NUM_NC) {
            static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
            return &backlight;
        }
        return nullptr;
    }
};

DECLARE_BOARD(CompactWifiBoardLCD);
