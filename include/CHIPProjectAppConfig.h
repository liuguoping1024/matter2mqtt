#pragma once

// 从 /dev/(u)random 读取 DRBG 种子。
#define CHIP_CONFIG_DEV_RANDOM_DRBG_SEED 1

// 包缓冲区按需从堆分配,不预留固定池。
#define CHIP_SYSTEM_CONFIG_PACKETBUFFER_POOL_SIZE 0

#define CHIP_CONFIG_SECURITY_TEST_MODE 0
