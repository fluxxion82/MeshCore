#pragma once

#include <RadioLib.h>

#define RH_RF95_MODEM_STATUS_CLEAR               0x10
#define RH_RF95_MODEM_STATUS_HEADER_INFO_VALID   0x08
#define RH_RF95_MODEM_STATUS_RX_ONGOING          0x04
#define RH_RF95_MODEM_STATUS_SIGNAL_SYNCHRONIZED 0x02
#define RH_RF95_MODEM_STATUS_SIGNAL_DETECTED     0x01

extern LinuxBoard board;

class LinuxSX1276 : public SX1276 {
  public:
    LinuxSX1276(Module *mod) : SX1276(mod) { }

    bool std_init(SPIClass* spi = NULL)
    {
      LinuxConfig config = board.config;

#ifdef LORA_CR
      uint8_t cr = LORA_CR;
#else
      uint8_t cr = config.lora_cr;
#endif

      Serial.printf("Radio begin freq=%f bw=%f sf=%d cr=%d power=%d\n",
                     config.lora_freq, config.lora_bw, config.lora_sf, cr, config.lora_tx_power);

      int status = begin(config.lora_freq, config.lora_bw, config.lora_sf, cr,
                         RADIOLIB_SX126X_SYNC_WORD_PRIVATE, config.lora_tx_power, 16);
      if (status != RADIOLIB_ERR_NONE) {
        Serial.print("ERROR: radio init failed: ");
        Serial.println(status);
        return false;
      }

#ifdef SX127X_CURRENT_LIMIT
      setCurrentLimit(SX127X_CURRENT_LIMIT);
#endif

      if (config.lora_rxen_pin != RADIOLIB_NC || config.lora_txen_pin != RADIOLIB_NC) {
        setRfSwitchPins(config.lora_rxen_pin, config.lora_txen_pin);
      }

      setCRC(1);

      return true;
    }

    bool isReceiving() {
      return (getModemStatus() &
         (RH_RF95_MODEM_STATUS_SIGNAL_DETECTED
        | RH_RF95_MODEM_STATUS_SIGNAL_SYNCHRONIZED
        | RH_RF95_MODEM_STATUS_HEADER_INFO_VALID)) != 0;
    }

    int tryScanChannel() {
      int16_t state = startChannelScan();
      RADIOLIB_ASSERT(state);

      unsigned long timeout = millis() + 16;
      while(!this->mod->hal->digitalRead(this->mod->getIrq()) && millis() < timeout) {
        this->mod->hal->yield();
        if(this->mod->hal->digitalRead(this->mod->getGpio())) {
          return(RADIOLIB_PREAMBLE_DETECTED);
        }
      }
      return 0;
    }
};
