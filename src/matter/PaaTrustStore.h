#pragma once

#include <credentials/attestation_verifier/DeviceAttestationVerifier.h>

#include <cstdint>
#include <vector>

namespace m2m {

// PAA 信任库:合并多个目录。CHIP 的 FileAttestationTrustStore 只接受一个目录。
class PaaTrustStore : public chip::Credentials::AttestationTrustStore
{
public:
    // 返回从该目录加载的证书数;目录不存在时为 0。
    size_t AddDirectory(const char * directory);
    size_t Count() const { return mCerts.size(); }

    CHIP_ERROR GetProductAttestationAuthorityCert(const chip::ByteSpan & skid,
                                                  chip::MutableByteSpan & outPaaDerBuffer) const override;

private:
    std::vector<std::vector<uint8_t>> mCerts;
};

} // namespace m2m
