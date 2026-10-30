#pragma once

#include <string>

namespace m2m {

// 创建存储目录,并让 CHIP 的持久化文件都落在其中。必须在 InitChipStack 之前调用。
bool InitStorageDirectory(const std::string & directory);

} // namespace m2m
