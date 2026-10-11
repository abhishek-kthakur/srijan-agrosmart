#pragma once

#include <SPI.h>

// Dedicated HSPI bus for the SD card (SCK/MISO/MOSI/CS in pins.h).
//
// Defined once in AgroSmart_NodeB.ino and shared by setup() (farm profile load
// before the tasks start) and vSdTask (CSV logging). The card must always be
// mounted through this object: mounting through the default SPI object uses the
// VSPI pins, which belong to the LoRa radio, so a card wired to HSPI is never
// found that way.
extern SPIClass spiSD;
