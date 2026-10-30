#pragma once

// 从 /dev/(u)random 读取 DRBG 种子。
#define CHIP_CONFIG_DEV_RANDOM_DRBG_SEED 1

// 包缓冲区按需从堆分配,不预留固定池。
#define CHIP_SYSTEM_CONFIG_PACKETBUFFER_POOL_SIZE 0

#define CHIP_CONFIG_SECURITY_TEST_MODE 0

#ifdef __cplusplus
// CHIP 把这些文件的路径写死在编译期(默认 /tmp)。改成运行时取 --storage-path 下的路径,见 src/matter/StoragePaths.cpp。
const char * Matter2MqttKvsPath();
const char * Matter2MqttFactoryPath();
const char * Matter2MqttConfigPath();
const char * Matter2MqttCountersPath();

#define CHIP_CONFIG_KVS_PATH Matter2MqttKvsPath()
#define CHIP_DEFAULT_FACTORY_PATH Matter2MqttFactoryPath()
#define CHIP_DEFAULT_CONFIG_PATH Matter2MqttConfigPath()
#define CHIP_DEFAULT_DATA_PATH Matter2MqttCountersPath()
#endif
