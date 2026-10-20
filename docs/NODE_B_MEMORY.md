# Node B - memory audit and strategy

Measured on the production firmware of the committed tree (ESP32 core 3.3.10, board "ESP32 Dev Module").
Method and numbers are reproducible: `python tools/build_all.py` for sizes, the serial boot report for the
board's own view, `xtensa-esp32-elf-size` and the linker map for the breakdown.

## 1. Verdict

Nothing is overloaded today. The firmware fits, boots in about a second, and your serial logs show about
158 KB of heap free with no reset. The constraint is **flash headroom**: with the board's default partition
the firmware fills 89.6% (90.0% with SRIJAN), which leaves little room to grow. **RAM is comfortable.**
A partition-scheme change (no code change) lowers flash use to 59-60%.

## 2. Flash

### 2.1 Size

| Build | Firmware | Default partition (1,310,720 B) | `min_spiffs` (1,966,080 B) |
|---|---|---|---|
| Node B plain | 1,175,896 B | 89.7% | 59.8% |
| Node B + SRIJAN | 1,180,784 B | 90.1% | 60.1% |
| Node B bench | 1,165,568 B | 88.9% | - |

(The IDE's own report rounds these to 89% and 90%.)

### 2.2 Where it goes

Image sections: code in flash 855,576 B, read-only data 202,148 B, interrupt code (IRAM) 90,555 B,
initialised data 25,429 B.

By library (linker map, code and constants):

| Library | Size | Share of image |
|---|---|---|
| WiFi stack (net80211) | 154,721 B | 13% |
| TCP/IP (lwip) | 130,918 B | 11% |
| TLS crypto (mbedcrypto) | 113,195 B | 10% |
| C library | 62,067 B | 5% |
| WiFi security (wpa_supplicant) | 59,674 B | 5% |
| WiFi driver (pp, phy) | 83,090 B | 7% |
| TLS (mbedtls) | 40,152 B | 3% |

The WiFi and TLS libraries named above add up to about 580 KB, roughly half of the image. They are required
for the Supabase upload over HTTPS. Our own tasks and the Arduino libraries make up a smaller part; the map
merges all string constants into one entry, so a precise per-file figure for our code is not quoted here.

### 2.3 Partition tables (4 MB flash)

| Scheme | App slot | Second app slot (OTA) | Data partition | Notes |
|---|---|---|---|---|
| default (now) | 1,310,720 B | 1,310,720 B (unused: Node B has no OTA) | 1,441,792 B (unused: no SPIFFS) | |
| `min_spiffs` | 1,966,080 B | 1,966,080 B | 131,072 B | keeps OTA possible |
| `no_ota` | 2,097,152 B | none | 1,966,080 B | |
| `huge_app` | 3,145,728 B | none | 917,504 B | |

Node B uses neither SPIFFS nor OTA, so about 2.7 MB of the flash chip is reserved but idle in the default
scheme. The NVS partition (farm ledger, health data) sits at the same address in every scheme.

## 3. RAM

### 3.1 Static (compile-time) RAM

50,909 B in use (data 25,429 + bss 25,480), 15.5% of the 327,680 B data RAM. The largest users are the
WiFi stack (14.9 KB), FreeRTOS (5.3 KB) and the Bluetooth/coexistence data the core links in (4.5 KB).

### 3.2 Heap (run-time)

| Moment | Free heap | Source |
|---|---|---|
| After all tasks started | 169,768-170,180 B | serial boot report (bare board) |
| Running, WiFi retrying | 157,864-157,980 B | serial HEALTH lines |
| Warning / critical thresholds | 32,000 / 16,000 B | `config.h` |

Fixed allocations already included in those figures:

| Item | Bytes |
|---|---|
| Queues (ten, see below) | 28,160 |
| Task stacks (plain build) | 37,888 |
| Task stacks (SRIJAN build) | 39,936 |

Queue storage: log 2 x 6,800 (50 entries each), cloud records 9,400 (50), cloud events 1,120, sensor 910,
feedback 390, command 350, irrigation log 440, SD records 1,880, heartbeat 70.

### 3.3 Stacks

Free stack at the worst point (60 s audit in your logs) against the allocation:

| Task | Allocated | Free at worst | Margin |
|---|---|---|---|
| Cloud | 8,192 B | 4,976 B | 61% |
| Environment | 4,096 B | 2,588 B | 63% |
| UART | 4,096 B | 2,240 B | 55% |
| Decision | 4,096 B | 1,840 B | 45% |
| LED | 3,072 B | 1,144 B | 37% |
| SD | 4,096 B | 1,260 B | 31% |
| Health | 6,144 B | not measured | - |
| LoRa | 4,096 B (6,144 with SRIJAN) | not measured (no radio on the bench) | - |

SD and LED have the thinnest margins, so they should not be reduced.

## 4. What is not measured yet

1. **Heap during an HTTPS upload.** TLS allocates tens of KB at once; the free heap and the largest
   contiguous block at that moment are unknown because the bench board has no WiFi credentials. This is the
   one RAM number that decides whether RAM is truly safe.
2. **Health and LoRa task stacks** under real traffic.
3. **Long-run heap trend** (fragmentation over days).

## 5. Strategy

In priority order:

1. **Change the partition scheme to `min_spiffs` (recommended, no code change).** Arduino IDE: Tools >
   Partition Scheme > "Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)"; or build with
   `esp32:esp32:esp32:PartitionScheme=min_spiffs`. Flash use falls from about 90% to about 60%, about
   790 KB of headroom, and OTA stays possible. The boot report prints the real chip and partition sizes, so
   confirm a 4 MB chip first (`Flash: chip 4096 KB`).
2. **Keep the guards.** The boot report warns at 85% of the partition, and `tools/build_all.py` flags
   large images. Check `python tools/build_all.py --partition min_spiffs` after adding features.
3. **Measure the TLS heap on Monday** (section 6). Only if the largest contiguous block is under about 60 KB
   during an upload, act: shrink the log queues first (each 50 entries is 6.8 KB), then the cloud record queue.
   Halving them frees about 11 KB and cuts outage buffering from about 25 hours to about 12.
4. **Do not trim stacks pre-emptively.** The saving would be 1-2 KB per task against a real overflow risk;
   SD and LED are already below 40% margin.
5. **Only if flash is still tight later:** drop optional features in this order - Node B bench code is
   already excluded from production; then review unused core features. Removing WiFi/TLS is not an option.

## 6. Monday measurements

1. Flash the bench build with real WiFi and Supabase credentials in `secrets.h`.
2. Watch the `HEALTH ... heap=` lines (every 10 s in bench mode) while uploads run, and note the lowest
   value.
3. Read the boot report line `Heap: free ... largest block ...` and the 60 s stack audit.
4. Run 30 minutes, then 24 hours, and compare the lowest heap value: a falling trend means a leak or
   fragmentation.
