#pragma once

#include <string>

namespace m2m {

// 从本机 OTBR REST 读取 active dataset(十六进制 TLV)。阻塞,不要在 Matter 线程调用。
bool ReadOtbrActiveDataset(std::string & hexDataset);

} // namespace m2m
