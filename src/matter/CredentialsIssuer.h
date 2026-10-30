#pragma once

#include <controller/OperationalCredentialsDelegate.h>
#include <credentials/CHIPCert.h>
#include <crypto/CHIPCryptoPAL.h>
#include <lib/core/CHIPPersistentStorageDelegate.h>
#include <lib/core/NodeId.h>
#include <lib/core/DataModelTypes.h>

namespace m2m {

// Fabric 的运营证书签发者。不用 CHIP 的 ExampleOperationalCredentialsIssuer:
// 它给所有设备发同一个公开的测试 IPK,证书 2031 年到期,且注明不可用于生产。
//
// 证书链为 RCAC -> NOC,不用 ICAC,证书不设到期时间(RFC 5280 的 99991231235959Z)。
// 根密钥、RCAC、IPK、控制器 node id 首次运行时生成并持久化,丢失即所有设备需重新配网。
class CredentialsIssuer : public chip::Controller::OperationalCredentialsDelegate
{
public:
    CHIP_ERROR Init(chip::PersistentStorageDelegate & storage);

    // 为控制器自身签发 NOC。
    CHIP_ERROR IssueControllerNoc(chip::FabricId fabricId, const chip::Crypto::P256PublicKey & publicKey,
                                  chip::MutableByteSpan & rcac, chip::MutableByteSpan & noc);

    chip::NodeId ControllerNodeId() const { return mControllerNodeId; }
    chip::ByteSpan Ipk() const { return chip::ByteSpan(mIpk); }

    CHIP_ERROR GenerateNOCChain(const chip::ByteSpan & csrElements, const chip::ByteSpan & csrNonce,
                                const chip::ByteSpan & attestationSignature, const chip::ByteSpan & attestationChallenge,
                                const chip::ByteSpan & DAC, const chip::ByteSpan & PAI,
                                chip::Callback::Callback<chip::Controller::OnNOCChainGeneration> * onCompletion) override;

    void SetNodeIdForNextNOCRequest(chip::NodeId nodeId) override { mNextNodeId = nodeId; }
    void SetFabricIdForNextNOCRequest(chip::FabricId fabricId) override { mNextFabricId = fabricId; }

private:
    CHIP_ERROR LoadOrCreateRootKey();
    CHIP_ERROR LoadOrCreateRcac();
    CHIP_ERROR LoadOrCreateIpk();
    CHIP_ERROR LoadOrCreateControllerNodeId();
    CHIP_ERROR IssueNoc(chip::NodeId nodeId, chip::FabricId fabricId, const chip::Crypto::P256PublicKey & publicKey,
                        chip::MutableByteSpan & noc);

    chip::PersistentStorageDelegate * mStorage = nullptr;
    chip::Crypto::P256Keypair mRootKey;
    uint8_t mRcac[chip::Credentials::kMaxDERCertLength];
    size_t mRcacLength = 0;
    uint8_t mIpk[chip::Crypto::CHIP_CRYPTO_SYMMETRIC_KEY_LENGTH_BYTES];
    chip::NodeId mControllerNodeId = chip::kUndefinedNodeId;
    chip::NodeId mNextNodeId       = chip::kUndefinedNodeId;
    chip::FabricId mNextFabricId   = chip::kUndefinedFabricId;
};

} // namespace m2m
