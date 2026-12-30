#pragma once
#include "../Project/Model.h"

/*  Changes to mixer tracks. Routes that would feed a track back into itself are refused. */
namespace son
{
Id addMixerTrack (Project&, std::string name = {});
Id cloneMixerTrack (Project&, Id source);
/** Whatever fed the track goes to its output instead. The master cannot be removed. */
void removeMixerTrack (Project&, Id);
void moveMixerTrack (Project&, Id, int newIndex);          // the master stays first

/** True when audio (or a sidechain key) from one track ends up in the other. */
[[nodiscard]] bool feeds (const Project&, Id from, Id to);
[[nodiscard]] bool canRoute (const Project&, Id from, Id to);
bool setOutput (Project&, Id track, Id target);
bool addSend (Project&, Id track, Id target, float level = 0.5f);
void removeSend (Project&, Id track, Id target);

void setEffect (Project&, Id track, int slot, EffectType);  // none empties the slot
void setPlugin (Project&, Id track, int slot, PluginRef);
void moveEffect (Project&, Id track, int from, int to);     // the ones between shift along
/** Puts a module in one of a distortion rack's places. If it already is in another one, the two change places. */
void setRackModule (EffectSlot&, int place, RackModule);
void swapRackModules (EffectSlot&, int from, int to);
bool setSidechain (Project&, Id track, int slot, Id source); // 0 = the track's own signal
/** Replaces a track's ten slots, giving them ids of their own. Sidechains are dropped. */
void setChain (Project&, Id track, std::array<EffectSlot, kEffectSlots>);
/** Repairs routes after loading: unknown targets and loops fall back to the master or disappear. */
void sanitiseRoutes (Project&);

/** Which tracks can be heard, given every mute and solo. */
struct Audibility
{
    std::vector<bool> open;      // the track passes sound
    std::vector<bool> sources;   // channels feeding it directly pass sound
};
[[nodiscard]] Audibility audibility (const Project&);
} // namespace son
