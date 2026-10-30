#include "CredentialsIssuer.h"

#include "common/Log.h"

#include <credentials/CHIPCert.h>
#include <lib/asn1/ASN1.h>
#include <lib/core/CHIPEncoding.h>
#include <lib/core/TLV.h>
#include <lib/support/CHIPMem.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/ScopedMemoryBuffer.h>

using namespace chip;
using namespace chip::Credentials;
using namespace chip::Crypto;

namespace m2m {

namespace {

constexpr char kRootKeyStorageKey[] = "m2m/root-key";
constexpr char kRcacStorageKey[]    = "m2m/rcac";
constexpr char kIpkStorageKey[]     = "m2m/ipk";
constexpr char kNodeIdStorageKey[]  = "m2m/node-id";

// 生效时间固定在过去:Hub 冷启动时时钟可能不准,设备一侧也可能只有固件编译时间。
CHIP_ERROR CertificateValidityStart(uint32_t & chipEpochTime)
{
    ASN1::ASN1UniversalTime start;
    CHIP_ZERO_AT(start);
    start.Year  = 2021;
    start.Month = 1;
    start.Day   = 1;
    return ASN1ToChipEpochTime(start, chipEpochTime);
}

CHIP_ERROR RandomNonZero64(uint64_t & value)
{
    do
    {
        ReturnErrorOnFailure(DRBG_get_bytes(reinterpret_cast<uint8_t *>(&value), sizeof(value)));
    } while (value == 0);
    return CHIP_NO_ERROR;
}

CHIP_ERROR RandomSerialNumber(int64_t & serial)
{
    uint64_t value;
    ReturnErrorOnFailure(RandomNonZero64(value));
    serial = static_cast<int64_t>(value >> 1);
    if (serial == 0)
    {
        serial = 1;
    }
    return CHIP_NO_ERROR;
}

} // namespace

CHIP_ERROR CredentialsIssuer::Init(PersistentStorageDelegate & storage)
{
    mStorage = &storage;
    ReturnErrorOnFailure(LoadOrCreateRootKey());
    ReturnErrorOnFailure(LoadOrCreateRcac());
    ReturnErrorOnFailure(LoadOrCreateIpk());
    return LoadOrCreateControllerNodeId();
}

CHIP_ERROR CredentialsIssuer::LoadOrCreateRootKey()
{
    P256SerializedKeypair serialized;
    uint16_t size  = static_cast<uint16_t>(serialized.Capacity());
    CHIP_ERROR err = mStorage->SyncGetKeyValue(kRootKeyStorageKey, serialized.Bytes(), size);
    if (err == CHIP_NO_ERROR)
    {
        ReturnErrorOnFailure(serialized.SetLength(size));
        err = mRootKey.Deserialize(serialized);
    }
    else if (err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND)
    {
        Log(LogLevel::kInfo, "generating Fabric root key");
        ReturnErrorOnFailure(mRootKey.Initialize(ECPKeyTarget::ECDSA));
        ReturnErrorOnFailure(mRootKey.Serialize(serialized));
        err = mStorage->SyncSetKeyValue(kRootKeyStorageKey, serialized.Bytes(), static_cast<uint16_t>(serialized.Length()));
    }
    ClearSecretData(serialized.Bytes(), serialized.Capacity());
    return err;
}

CHIP_ERROR CredentialsIssuer::LoadOrCreateRcac()
{
    uint16_t size  = sizeof(mRcac);
    CHIP_ERROR err = mStorage->SyncGetKeyValue(kRcacStorageKey, mRcac, size);
    if (err == CHIP_NO_ERROR)
    {
        mRcacLength = size;
        return CHIP_NO_ERROR;
    }
    VerifyOrReturnError(err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND, err);

    uint64_t rcacId;
    ReturnErrorOnFailure(RandomNonZero64(rcacId));

    ChipDN dn;
    ReturnErrorOnFailure(dn.AddAttribute_MatterRCACId(rcacId));

    X509CertRequestParams params;
    ReturnErrorOnFailure(RandomSerialNumber(params.SerialNumber));
    ReturnErrorOnFailure(CertificateValidityStart(params.ValidityStart));
    params.ValidityEnd = kNullCertTime;
    params.SubjectDN   = dn;
    params.IssuerDN    = dn;

    MutableByteSpan rcac(mRcac);
    ReturnErrorOnFailure(NewRootX509Cert(params, mRootKey, rcac));
    mRcacLength = rcac.size();
    return mStorage->SyncSetKeyValue(kRcacStorageKey, mRcac, static_cast<uint16_t>(mRcacLength));
}

CHIP_ERROR CredentialsIssuer::LoadOrCreateIpk()
{
    uint16_t size  = sizeof(mIpk);
    CHIP_ERROR err = mStorage->SyncGetKeyValue(kIpkStorageKey, mIpk, size);
    if (err == CHIP_NO_ERROR)
    {
        VerifyOrReturnError(size == sizeof(mIpk), CHIP_ERROR_INTEGRITY_CHECK_FAILED);
        return CHIP_NO_ERROR;
    }
    VerifyOrReturnError(err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND, err);

    ReturnErrorOnFailure(DRBG_get_bytes(mIpk, sizeof(mIpk)));
    return mStorage->SyncSetKeyValue(kIpkStorageKey, mIpk, sizeof(mIpk));
}

CHIP_ERROR CredentialsIssuer::LoadOrCreateControllerNodeId()
{
    uint8_t buffer[sizeof(uint64_t)];
    uint16_t size  = sizeof(buffer);
    CHIP_ERROR err = mStorage->SyncGetKeyValue(kNodeIdStorageKey, buffer, size);
    if (err == CHIP_NO_ERROR)
    {
        VerifyOrReturnError(size == sizeof(buffer), CHIP_ERROR_INTEGRITY_CHECK_FAILED);
        mControllerNodeId = Encoding::LittleEndian::Get64(buffer);
        return CHIP_NO_ERROR;
    }
    VerifyOrReturnError(err == CHIP_ERROR_PERSISTED_STORAGE_VALUE_NOT_FOUND, err);

    do
    {
        ReturnErrorOnFailure(RandomNonZero64(mControllerNodeId));
    } while (!IsOperationalNodeId(mControllerNodeId));

    Encoding::LittleEndian::Put64(buffer, mControllerNodeId);
    return mStorage->SyncSetKeyValue(kNodeIdStorageKey, buffer, sizeof(buffer));
}

CHIP_ERROR CredentialsIssuer::IssueNoc(NodeId nodeId, FabricId fabricId, const P256PublicKey & publicKey, MutableByteSpan & noc)
{
    ChipDN issuerDn;
    ReturnErrorOnFailure(ExtractSubjectDNFromX509Cert(ByteSpan(mRcac, mRcacLength), issuerDn));

    ChipDN subjectDn;
    ReturnErrorOnFailure(subjectDn.AddAttribute_MatterFabricId(fabricId));
    ReturnErrorOnFailure(subjectDn.AddAttribute_MatterNodeId(nodeId));

    X509CertRequestParams params;
    ReturnErrorOnFailure(RandomSerialNumber(params.SerialNumber));
    ReturnErrorOnFailure(CertificateValidityStart(params.ValidityStart));
    params.ValidityEnd = kNullCertTime;
    params.SubjectDN   = subjectDn;
    params.IssuerDN    = issuerDn;

    return NewNodeOperationalX509Cert(params, publicKey, mRootKey, noc);
}

CHIP_ERROR CredentialsIssuer::IssueControllerNoc(FabricId fabricId, const P256PublicKey & publicKey, MutableByteSpan & rcac,
                                                 MutableByteSpan & noc)
{
    mNextFabricId = fabricId;
    ReturnErrorOnFailure(CopySpanToMutableSpan(ByteSpan(mRcac, mRcacLength), rcac));
    return IssueNoc(mControllerNodeId, fabricId, publicKey, noc);
}

CHIP_ERROR CredentialsIssuer::GenerateNOCChain(const ByteSpan & csrElements, const ByteSpan & csrNonce,
                                               const ByteSpan & attestationSignature, const ByteSpan & attestationChallenge,
                                               const ByteSpan & DAC, const ByteSpan & PAI,
                                               Callback::Callback<Controller::OnNOCChainGeneration> * onCompletion)
{
    VerifyOrReturnError(mStorage != nullptr, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(mNextNodeId != kUndefinedNodeId, CHIP_ERROR_INCORRECT_STATE);
    VerifyOrReturnError(mNextFabricId != kUndefinedFabricId, CHIP_ERROR_INCORRECT_STATE);

    TLV::TLVReader reader;
    reader.Init(csrElements);
    if (reader.GetType() == TLV::kTLVType_NotSpecified)
    {
        ReturnErrorOnFailure(reader.Next());
    }
    ReturnErrorOnFailure(reader.Expect(TLV::kTLVType_Structure, TLV::AnonymousTag()));
    TLV::TLVType containerType;
    ReturnErrorOnFailure(reader.EnterContainer(containerType));
    ReturnErrorOnFailure(reader.Next(TLV::kTLVType_ByteString, TLV::ContextTag(1)));
    ByteSpan csr(reader.GetReadPoint(), reader.GetLength());
    ReturnErrorOnFailure(reader.ExitContainer(containerType));

    P256PublicKey publicKey;
    ReturnErrorOnFailure(VerifyCertificateSigningRequest(csr.data(), csr.size(), publicKey));

    Platform::ScopedMemoryBuffer<uint8_t> nocBuffer;
    VerifyOrReturnError(nocBuffer.Alloc(kMaxDERCertLength), CHIP_ERROR_NO_MEMORY);
    MutableByteSpan noc(nocBuffer.Get(), kMaxDERCertLength);
    ReturnErrorOnFailure(IssueNoc(mNextNodeId, mNextFabricId, publicKey, noc));
    mNextNodeId = kUndefinedNodeId;

    IdentityProtectionKeySpan ipk(mIpk);
    onCompletion->mCall(onCompletion->mContext, CHIP_NO_ERROR, noc, ByteSpan(), ByteSpan(mRcac, mRcacLength), MakeOptional(ipk),
                        Optional<NodeId>());
    return CHIP_NO_ERROR;
}

} // namespace m2m
