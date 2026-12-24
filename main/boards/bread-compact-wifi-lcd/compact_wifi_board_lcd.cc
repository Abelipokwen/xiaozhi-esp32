#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "display/display.h"
#include "system_reset.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "mcp_server.h"
#include "lamp_controller.h"
#include "led/single_led.h"

#include <esp_log.h>
#include <driver/uart.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstring>

#define TAG "CompactWifiBoardLCD"

class CompactWifiBoardLCD : public WifiBoard {
private:
    Button boot_button_;
    Display* display_;

    static void UartRxTask(void* arg) {
        std::string penimbal = "";
        uint8_t bait;
        DeviceState statusTerakhir = kDeviceStateUnknown;

        while (true) {
            auto& app = Application::GetInstance();
            DeviceState statusSemasa = app.GetDeviceState();
            
            static TickType_t masa_akhir_jam = 0;
            if ((xTaskGetTickCount() - masa_akhir_jam) > pdMS_TO_TICKS(15000)) {
                masa_akhir_jam = xTaskGetTickCount();
                time_t sekarang;
                struct tm info_masa;
                time(&sekarang);
                localtime_r(&sekarang, &info_masa);
            
                if (info_masa.tm_year + 1900 >= 2025) {
                    char buf_jam[16];
                    snprintf(buf_jam, sizeof(buf_jam), "TIME:%02d:%02d\n", info_masa.tm_hour, info_masa.tm_min);
                    uart_write_bytes(UART_NUM_1, buf_jam, strlen(buf_jam));
                }
            }

            // 1. Jika status AI berubah, hantar ke ESP32 Utama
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
                            // Tolak HANYA apabila sedang SPEAKING (IDLE & LISTENING dibenarkan)
                            if (!arahan.empty() && app.GetDeviceState() != kDeviceStateSpeaking) {
                                app.WakeWordInvoke(arahan);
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
                Property("tahap", kPropertyTypeInteger, 50)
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
        display_ = new NoDisplay();
        InitializeUart();
        InitializeButtons();
        InitializeTools();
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
};

DECLARE_BOARD(CompactWifiBoardLCD);
