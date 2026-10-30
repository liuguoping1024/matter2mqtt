#include "Commands.h"

#include <app-common/zap-generated/cluster-objects.h>
#include <controller/InvokeInteraction.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace m2m {

namespace {

// 等 CASE 会话建好再发,发完等响应后自行释放。
class CommandContext
{
public:
    CommandContext(const NodeCommand & command, std::function<void(CHIP_ERROR)> done) :
        mCommand(command), mDone(std::move(done)), mOnConnected(HandleConnected, this), mOnFailure(HandleFailure, this)
    {}

    CHIP_ERROR Connect(Controller::DeviceCommissioner & commissioner)
    {
        return commissioner.GetConnectedDevice(mCommand.node, &mOnConnected, &mOnFailure);
    }

private:
    static void HandleConnected(void * context, Messaging::ExchangeManager & exchangeManager, const SessionHandle & session)
    {
        auto * self    = static_cast<CommandContext *>(context);
        CHIP_ERROR err = self->Send(exchangeManager, session);
        if (err != CHIP_NO_ERROR)
        {
            self->Finish(err);
        }
    }

    static void HandleFailure(void * context, const ScopedNodeId &, CHIP_ERROR error)
    {
        static_cast<CommandContext *>(context)->Finish(error);
    }

    template <typename Request>
    CHIP_ERROR Invoke(Messaging::ExchangeManager & exchangeManager, const SessionHandle & session, const Request & request)
    {
        auto onSuccess = [this](const ConcreteCommandPath &, const StatusIB &, const auto &) { Finish(CHIP_NO_ERROR); };
        auto onFailure = [this](CHIP_ERROR error) { Finish(error); };
        return Controller::InvokeCommandRequest(&exchangeManager, session, mCommand.endpoint, request, onSuccess, onFailure);
    }

    CHIP_ERROR Send(Messaging::ExchangeManager & exchangeManager, const SessionHandle & session)
    {
        switch (mCommand.type)
        {
        case NodeCommand::Type::kOn:
            return Invoke(exchangeManager, session, OnOff::Commands::On::Type());
        case NodeCommand::Type::kOff:
            return Invoke(exchangeManager, session, OnOff::Commands::Off::Type());
        case NodeCommand::Type::kToggle:
            return Invoke(exchangeManager, session, OnOff::Commands::Toggle::Type());
        case NodeCommand::Type::kMoveToLevel: {
            LevelControl::Commands::MoveToLevelWithOnOff::Type request;
            request.level = static_cast<uint8_t>(mCommand.arg1);
            request.transitionTime.SetNonNull(mCommand.transitionTime);
            return Invoke(exchangeManager, session, request);
        }
        case NodeCommand::Type::kMoveToHueSaturation: {
            ColorControl::Commands::MoveToHueAndSaturation::Type request;
            request.hue            = static_cast<uint8_t>(mCommand.arg1);
            request.saturation     = static_cast<uint8_t>(mCommand.arg2);
            request.transitionTime = mCommand.transitionTime;
            return Invoke(exchangeManager, session, request);
        }
        case NodeCommand::Type::kMoveToColor: {
            ColorControl::Commands::MoveToColor::Type request;
            request.colorX         = mCommand.arg1;
            request.colorY         = mCommand.arg2;
            request.transitionTime = mCommand.transitionTime;
            return Invoke(exchangeManager, session, request);
        }
        case NodeCommand::Type::kMoveToColorTemperature: {
            ColorControl::Commands::MoveToColorTemperature::Type request;
            request.colorTemperatureMireds = mCommand.arg1;
            request.transitionTime         = mCommand.transitionTime;
            return Invoke(exchangeManager, session, request);
        }
        }
        return CHIP_ERROR_INVALID_ARGUMENT;
    }

    void Finish(CHIP_ERROR error)
    {
        mDone(error);
        delete this;
    }

    NodeCommand mCommand;
    std::function<void(CHIP_ERROR)> mDone;
    Callback::Callback<OnDeviceConnected> mOnConnected;
    Callback::Callback<OnDeviceConnectionFailure> mOnFailure;
};

} // namespace

CHIP_ERROR SendCommand(Controller::DeviceCommissioner & commissioner, const NodeCommand & command,
                       std::function<void(CHIP_ERROR)> done)
{
    auto * context = new CommandContext(command, std::move(done));
    CHIP_ERROR err = context->Connect(commissioner);
    if (err != CHIP_NO_ERROR)
    {
        delete context;
    }
    return err;
}

} // namespace m2m
