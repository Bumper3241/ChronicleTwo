#include "common.h"

#include <libvu0.h>

#include <algorithm>
#include <map>
#include <memory>
#include <utility>

#include "arena_root.hpp"
#include "character.hpp"
#include "effscript.hpp"
#include "fnf_effects.hpp"
#include "log/log.hpp"
#include "mainloop.hpp"
#include "mg_memory.hpp"
#include "mg_texture.hpp"
#include "mglib.hpp"
#include "platform/arena.hpp"
#include "scene.hpp"
#include "scenesnd.hpp"

namespace dc2::fnf::effects {
namespace {

constexpr int kRoom = 0x80000; // Quadwords for models and pictures.
constexpr int kHeap = 0x40000; // Quadwords for what runs.

/**
 * A running effect of a song.
 */
struct Active {
    _EFF_SCRIPT *script = nullptr;
    Change       change;
    Place        place;
    int          owner = -1;
};

/**
 * Their manager and its memory.
 */
struct Stage {
    CEffectScriptMan manager;
    mgCMemory        room;
    mgCMemory        work;
    mgCMemory        heap;
    bool             ready = false;
};

int                           first_block = -1;
u_long128                    *room_root = nullptr;
u_long128                    *work_root = nullptr;
std::unique_ptr<Stage>        stage;
std::map<std::string, Active> running;

bool Alive(const _EFF_SCRIPT *script) {
    for (const _EFF_SCRIPT *one = stage ? stage->manager.head : nullptr; one != nullptr; one = one->next) {
        if (one == script) {
            return true;
        }
    }
    return false;
}

// What an effect is turned around is where it began, or its character.
void Follow(Active &one) {
    one.change.place = one.place;
    CScene      *scene = one.owner >= 0 ? GetMainScene() : nullptr;
    CCharacter2 *owner = scene != nullptr ? scene->GetCharacter(one.owner) : nullptr;
    if (owner != nullptr) {
        owner->GetPosition(one.change.from.data());
        for (std::size_t i = 0; i < 3; ++i) {
            one.change.to[i] = one.change.from[i] + one.place.at[i];
        }
    } else if (one.owner < 0) {
        std::copy_n(one.place.at.begin(), 3, one.change.to.begin());
    }
}

bool Ready() {
    if (stage && stage->ready) {
        return true;
    }
    if (first_block < 0) {
        return false;
    }
    stage = std::make_unique<Stage>();
    stage->room.stSetBuffer(ArenaRoot(&room_root, kRoom, "FnfEffects"), kRoom * kArenaHeadroom);
    stage->work.stSetBuffer(ArenaRoot(&work_root, kHeap, "FnfEffectHeap"), kHeap * kArenaHeadroom);
    constexpr int size = kHeap * kArenaHeadroom - 64;
    u_long128    *storage = stage->work.stAlloc64(size);
    if (storage == nullptr) {
        stage.reset();
        return false;
    }
    stage->heap.SetHeapMem(storage, size);
    stage->manager.Initialize(&stage->room, first_block, kBlocks);
    stage->manager.SetWorkBuffer(&stage->heap);
    stage->ready = true;
    return true;
}

int NumberOf(std::string_view script) {
    for (int i = 0; i < EFF_SPT_BASE_DEF_NUM && eff_spt_base_def[i].name[0] != 0; ++i) {
        if (script == eff_spt_base_def[i].script) {
            return i;
        }
    }
    return -1;
}

} // namespace

void Change::Apply(float *position) const {
    sceVu0FMATRIX matrix;
    sceVu0FVECTOR away;
    for (std::size_t i = 0; i < 3; ++i) {
        away[i] = (position[i] - from[i]) * place.size;
    }
    away[3] = 0.0f;
    sceVu0UnitMatrix(matrix);
    sceVu0RotMatrixX(matrix, matrix, place.turn[0]);
    sceVu0RotMatrixY(matrix, matrix, place.turn[1]);
    sceVu0RotMatrixZ(matrix, matrix, place.turn[2]);
    sceVu0ApplyMatrix(away, matrix, away);
    for (std::size_t i = 0; i < 3; ++i) {
        position[i] = to[i] + away[i];
    }
}

const Change *ChangeOf(const _EFF_SCRIPT *script) {
    for (const auto &[id, one] : running) {
        if (one.script == script) {
            return &one.change;
        }
    }
    return nullptr;
}

void SetBlocks(int first) {
    // The pictures went with the old table.
    running.clear();
    if (stage) {
        stage->manager.AllClearEffSpt();
        stage.reset();
    }
    first_block = first;
}

bool Load(std::string_view script) {
    const int number = NumberOf(script);
    if (number < 0 || !Ready()) {
        return false;
    }
    if (stage->manager.LoadBaseEffSpt(number, nullptr, -1) < 0) {
        CT_LOG_WARN(Data, "fnf: the effect {} could not be loaded", script);
        return false;
    }
    return true;
}

bool Spawn(const std::string &id, std::string_view script, const Start &start) {
    End(id, true);
    if (!Load(script)) {
        return false;
    }
    // Only one with a character has an owner; the others have a number no character has.
    _EFF_SCRIPT *effect = stage->manager.CreateEffSpt(NumberOf(script), start.owner, 0);
    if (effect == nullptr) {
        return false;
    }
    Active one;
    one.script = effect;
    one.owner = start.owner;
    one.place = start.place;
    std::copy_n(start.place.at.begin(), 3, one.change.from.begin());
    Follow(one);
    std::copy_n(one.change.from.begin(), 3, effect->work_vect1);
    std::copy_n(start.second.begin(), 3, effect->work_vect2);
    effect->target_id = start.owner;
    for (const auto &[index, value] : start.values) {
        if (index >= 0 && index < EFF_SPT_VALUE_MAX) {
            if (const int *whole = std::get_if<int>(&value)) {
                effect->value[index].i = *whole;
            } else {
                effect->value[index].f = std::get<float>(value);
            }
        }
    }
    running[id] = one;
    return true;
}

void Move(const std::string &id, const Place &place) {
    if (const auto found = running.find(id); found != running.end()) {
        found->second.place = place;
        Follow(found->second);
    }
}

bool Running(const std::string &id) { return running.contains(id); }

void End(const std::string &id, bool now) {
    const auto found = running.find(id);
    if (found == running.end()) {
        return;
    }
    if (!now) {
        found->second.script->prog_no = EFFECT_SCRIPT_PROG_FINISH;
        return;
    }
    if (Alive(found->second.script)) {
        stage->manager.DeleteEffSpt(found->second.script);
    }
    running.erase(found);
}

void Clear() {
    running.clear();
    if (!stage) {
        return;
    }
    std::array<int, EFF_SPT_BASE_MAX + 1> blocks{};
    stage->manager.AllClearEffSpt();
    stage->manager.ClearBaseFromLevel(0, blocks);
    for (const int block : blocks) {
        if (block < 0) {
            break;
        }
        mgTexManager.DeleteBlock(block);
    }
    stage.reset();
}

void Step() {
    if (running.empty() && (!stage || stage->manager.head == nullptr)) {
        return;
    }
    for (auto &[id, one] : running) {
        Follow(one);
    }
    stage->manager.Step();
    std::erase_if(running, [](const auto &entry) { return !Alive(entry.second.script); });
}

void Draw() {
    if (stage && stage->manager.head != nullptr) {
        stage->manager.Draw();
    }
}

} // namespace dc2::fnf::effects
