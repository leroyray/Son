#pragma once
#include "../Plugins/PluginInstance.h"
#include "../Project/Model.h"
#include <map>
#include <optional>

/*  What can be automated, and which automation clip is in charge when. */
namespace son
{
/** Between a control's position, 0 to 1, and its value. */
struct ParamScale
{
    float low = 0, high = 1, exponent = 1;
    bool steps = false;
    ParamScale() = default;
    explicit ParamScale (const ParamInfo&) noexcept;
    [[nodiscard]] float value (float position) const noexcept;
    [[nodiscard]] float position (float value) const noexcept;
};

struct TargetInfo
{
    std::string owner, label;       // "Bass", "Filter cutoff"
    ParamInfo range;
    float value = 0;                // what the control itself is set to
    std::shared_ptr<PluginInstance> plugin;     // for a plugin's own parameters, which run from 0 to 1
    int parameter = -1;
};
/** Empty when the target no longer exists or its plugin is missing. */
[[nodiscard]] std::optional<TargetInfo> findTarget (const Project&, const AutomationTarget&, const PluginLookup& = {});
/** Everything that a channel, mixer track or effect slot offers. */
[[nodiscard]] std::vector<AutomationTarget> targetsOf (const Project&, Id owner, const PluginLookup& = {});
/** A synthesizer setting by its key; null if there is none. */
[[nodiscard]] float* synthField (SynthParams&, const std::string& key);
[[nodiscard]] float* samplerField (SamplerParams&, const std::string& key);

/** A stretch of the song in which one clip decides the value. */
struct AutomationSpan { Tick from = 0, to = 0, origin = 0; Cow<AutomationCurve> curve; };
using AutomationLane = std::vector<AutomationSpan>;     // in order, without overlaps
/** The clips that count, by target. Where clips overlap the later start wins; muted ones are left out. */
[[nodiscard]] std::map<AutomationTarget, AutomationLane> automationLanes (const Project&);
/** After a clip its last value holds. Empty before the first one, where the control itself decides. */
[[nodiscard]] std::optional<float> laneValue (const AutomationLane&, double tick) noexcept;

/** Adds a level line at the control's present position, over the loop region or the whole song, on a track with room. */
Id addAutomationClip (Project&, const AutomationTarget&, const std::string& name, float position);
} // namespace son
