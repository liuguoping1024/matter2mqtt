#include "Commands.h"

#include <app-common/zap-generated/cluster-objects.h>
#include <controller/InvokeInteraction.h>

using namespace chip;
using namespace chip::app;
using namespace chip::app::Clusters;

namespace m2m {

namespace {

class ConnectedCall
{
public:
    ConnectedCall(std::function<void(Messaging::ExchangeManager &, const SessionHandle &)> onConnected,
                  std::function<void(CHIP_ERROR)> onFailure) :
        mOnConnected(std::move(onConnected)),
        mOnFailure(std::move(onFailure)), mConnectedCallback(HandleConnected, this), mFailureCallback(HandleFailure, this)
    {}

    CHIP_ERROR Connect(Controller::DeviceCommissioner & commissioner, NodeId node)
    {
        return commissioner.GetConnectedDevice(node, &mConnectedCallback, &mFailureCallback);
    }

private:
    static void HandleConnected(void * context, Messaging::ExchangeManager & exchangeManager, const SessionHandle & session)
    {
        auto * self = static_cast<ConnectedCall *>(context);
        self->mOnConnected(exchangeManager, session);
        delete self;
    }

    static void HandleFailure(void * context, const ScopedNodeId &, CHIP_ERROR error)
    {
        auto * self = static_cast<ConnectedCall *>(context);
        self->mOnFailure(error);
        delete self;
    }

    std::function<void(Messaging::ExchangeManager &, const SessionHandle &)> mOnConnected;
    std::function<void(CHIP_ERROR)> mOnFailure;
    Callback::Callback<OnDeviceConnected> mConnectedCallback;
    Callback::Callback<OnDeviceConnectionFailure> mFailureCallback;
};

template <typename Request>
CHIP_ERROR Invoke(Messaging::ExchangeManager & exchangeManager, const SessionHandle & session, EndpointId endpoint, const Request & request,
                  const std::function<void(CHIP_ERROR)> & done)
{
    auto onSuccess = [done](const ConcreteCommandPath &, const StatusIB &, const auto &) { done(CHIP_NO_ERROR); };
    auto onFailure = [done](CHIP_ERROR error) { done(error); };
    return Controller::InvokeCommandRequest(&exchangeManager, session, endpoint, request, onSuccess, onFailure);
}

CHIP_ERROR Send(Messaging::ExchangeManager & em, const SessionHandle & session, const NodeCommand & c, const std::function<void(CHIP_ERROR)> & done)
{
    namespace Level = LevelControl::Commands;
    namespace Color = ColorControl::Commands;
    const auto u8 = [](uint16_t value) { return static_cast<uint8_t>(value > 255 ? 255 : value); };
    const auto levelMode = [](uint16_t mode) { return static_cast<LevelControl::MoveModeEnum>(mode); };
    const auto levelStep = [](uint16_t mode) { return static_cast<LevelControl::StepModeEnum>(mode); };
    const auto colorMove = [](uint16_t mode) { return static_cast<ColorControl::MoveModeEnum>(mode); };
    const auto colorStep = [](uint16_t mode) { return static_cast<ColorControl::StepModeEnum>(mode); };

    switch (c.type)
    {
    case NodeCommand::Type::kOn:
        return Invoke(em, session, c.endpoint, OnOff::Commands::On::Type(), done);
    case NodeCommand::Type::kOff:
        return Invoke(em, session, c.endpoint, OnOff::Commands::Off::Type(), done);
    case NodeCommand::Type::kToggle:
        return Invoke(em, session, c.endpoint, OnOff::Commands::Toggle::Type(), done);
    case NodeCommand::Type::kMoveToLevel: {
        Level::MoveToLevel::Type request;
        request.level = u8(c.a);
        request.transitionTime.SetNonNull(c.transitionTime);
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMoveToLevelWithOnOff: {
        Level::MoveToLevelWithOnOff::Type request;
        request.level = u8(c.a);
        request.transitionTime.SetNonNull(c.transitionTime);
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMove: {
        Level::Move::Type request;
        request.moveMode = levelMode(c.a);
        request.rate.SetNonNull(u8(c.b));
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMoveWithOnOff: {
        Level::MoveWithOnOff::Type request;
        request.moveMode = levelMode(c.a);
        request.rate.SetNonNull(u8(c.b));
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kStep: {
        Level::Step::Type request;
        request.stepMode = levelStep(c.a);
        request.stepSize = u8(c.b);
        request.transitionTime.SetNonNull(c.transitionTime);
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kStepWithOnOff: {
        Level::StepWithOnOff::Type request;
        request.stepMode = levelStep(c.a);
        request.stepSize = u8(c.b);
        request.transitionTime.SetNonNull(c.transitionTime);
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kLevelStop:
        return Invoke(em, session, c.endpoint, Level::Stop::Type(), done);
    case NodeCommand::Type::kMoveToColorTemperature: {
        Color::MoveToColorTemperature::Type request;
        request.colorTemperatureMireds = c.a;
        request.transitionTime         = c.transitionTime;
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMoveToHueAndSaturation: {
        Color::MoveToHueAndSaturation::Type request;
        request.hue            = u8(c.a);
        request.saturation     = u8(c.b);
        request.transitionTime = c.transitionTime;
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kEnhancedMoveToHueAndSaturation: {
        Color::EnhancedMoveToHueAndSaturation::Type request;
        request.enhancedHue    = c.a;
        request.saturation     = u8(c.b);
        request.transitionTime = c.transitionTime;
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMoveToHue: {
        Color::MoveToHue::Type request;
        request.hue            = u8(c.a);
        request.direction      = static_cast<ColorControl::DirectionEnum>(c.b);
        request.transitionTime = c.transitionTime;
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kEnhancedMoveToHue: {
        Color::EnhancedMoveToHue::Type request;
        request.enhancedHue    = c.a;
        request.direction      = static_cast<ColorControl::DirectionEnum>(c.b);
        request.transitionTime = c.transitionTime;
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMoveToSaturation: {
        Color::MoveToSaturation::Type request;
        request.saturation     = u8(c.a);
        request.transitionTime = c.transitionTime;
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMoveToColor: {
        Color::MoveToColor::Type request;
        request.colorX         = c.a;
        request.colorY         = c.b;
        request.transitionTime = c.transitionTime;
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMoveHue: {
        Color::MoveHue::Type request;
        request.moveMode = colorMove(c.a);
        request.rate     = u8(c.b);
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kStepHue: {
        Color::StepHue::Type request;
        request.stepMode       = colorStep(c.a);
        request.stepSize       = u8(c.b);
        request.transitionTime = u8(c.transitionTime);
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMoveSaturation: {
        Color::MoveSaturation::Type request;
        request.moveMode = colorMove(c.a);
        request.rate     = u8(c.b);
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kStepSaturation: {
        Color::StepSaturation::Type request;
        request.stepMode       = colorStep(c.a);
        request.stepSize       = u8(c.b);
        request.transitionTime = u8(c.transitionTime);
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kMoveColorTemperature: {
        Color::MoveColorTemperature::Type request;
        request.moveMode                      = colorMove(c.a);
        request.rate                          = c.b;
        request.colorTemperatureMinimumMireds = c.c;
        request.colorTemperatureMaximumMireds = c.d;
        return Invoke(em, session, c.endpoint, request, done);
    }
    case NodeCommand::Type::kStepColorTemperature: {
        Color::StepColorTemperature::Type request;
        request.stepMode                      = colorStep(c.a);
        request.stepSize                      = c.b;
        request.transitionTime                = c.transitionTime;
        request.colorTemperatureMinimumMireds = c.c;
        request.colorTemperatureMaximumMireds = c.d;
        return Invoke(em, session, c.endpoint, request, done);
    }
    }
    return CHIP_ERROR_INVALID_ARGUMENT;
}

} // namespace

CHIP_ERROR WithConnectedDevice(Controller::DeviceCommissioner & commissioner, NodeId node,
                               std::function<void(Messaging::ExchangeManager &, const SessionHandle &)> onConnected,
                               std::function<void(CHIP_ERROR)> onFailure)
{
    auto * call    = new ConnectedCall(std::move(onConnected), std::move(onFailure));
    CHIP_ERROR err = call->Connect(commissioner, node);
    if (err != CHIP_NO_ERROR)
    {
        delete call;
    }
    return err;
}

CHIP_ERROR SendCommand(Controller::DeviceCommissioner & commissioner, const NodeCommand & command, std::function<void(CHIP_ERROR)> done)
{
    return WithConnectedDevice(
        commissioner, command.node,
        [command, done](Messaging::ExchangeManager & exchangeManager, const SessionHandle & session) {
            CHIP_ERROR err = Send(exchangeManager, session, command, done);
            if (err != CHIP_NO_ERROR)
            {
                done(err);
            }
        },
        done);
}

} // namespace m2m
