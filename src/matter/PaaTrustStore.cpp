#include "PaaTrustStore.h"

#include <credentials/attestation_verifier/FileAttestationTrustStore.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/support/Span.h>

using namespace chip;

namespace m2m {

size_t PaaTrustStore::AddDirectory(const char * directory)
{
    auto certs = Credentials::LoadAllX509DerCerts(directory, Credentials::CertificateValidationMode::kPAA);
    size_t count = certs.size();
    mCerts.insert(mCerts.end(), std::make_move_iterator(certs.begin()), std::make_move_iterator(certs.end()));
    return count;
}

CHIP_ERROR PaaTrustStore::GetProductAttestationAuthorityCert(const ByteSpan & skid, MutableByteSpan & outPaaDerBuffer) const
{
    VerifyOrReturnError(skid.size() == Crypto::kSubjectKeyIdentifierLength, CHIP_ERROR_INVALID_ARGUMENT);

    for (const auto & cert : mCerts)
    {
        uint8_t skidBuffer[Crypto::kSubjectKeyIdentifierLength];
        MutableByteSpan certSkid(skidBuffer);
        const ByteSpan certSpan(cert.data(), cert.size());
        if (Crypto::ExtractSKIDFromX509Cert(certSpan, certSkid) == CHIP_NO_ERROR && skid.data_equal(certSkid))
        {
            return CopySpanToMutableSpan(certSpan, outPaaDerBuffer);
        }
    }
    return CHIP_ERROR_CA_CERT_NOT_FOUND;
}

} // namespace m2m
