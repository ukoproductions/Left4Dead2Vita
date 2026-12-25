// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 Trains: func_tracktrain on its path_tracks (c3m1's ferry, c5m4's float, c11m2's dumpster,
// c12m3's engine, c13m1's bunker door, the helicopters). Pure rules, no entity system: game/entities
// feeds it and moves the brushes. Rules [SDK] CFuncTrackTrain, CPathTrack; checked against server.dll
// [Bin]: step 0x101f55c0, look-ahead 0x1012d130, speed 0x101f73f0, arrival 0x101f4010, dead end
// 0x101f2750, start 0x101f5be0, blocked 0x101f3b60.
//
// Left out, because no map has them [Data]: driving one (func_traincontrols), its own sounds (none has a
// move, ping or start sound, and without one the stop sound never plays), the output each step fires.
// Every train in the maps keeps its orientation (spawnflag 16, or orientationtype 0).
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <vector>

namespace track {

// path_track spawnflags.
constexpr uint32_t kDisabled = 1, kFireOnce = 2, kBranchReverse = 4, kDisableTrain = 8, kTeleport = 16, kAlternate = 0x8000;
// func_tracktrain spawnflags.
constexpr uint32_t kNoControl = 2, kPassable = 8, kFixedOrientation = 16, kPlayerCannotBlock = 512;

constexpr float kLook = 0.1f;          // seconds ahead: a point counts as passed this much early
constexpr float kNudge = 0.1f;         // the speed a train that is to speed up starts with
constexpr float kDefaultSpeed = 100.f; // without "startspeed"
constexpr float kBlockerDamage = 500.f;  // [Bin] to an infected in its way that cannot be pushed on

struct Node {
    int entity = -1;
    float at[3] = {0, 0, 0};
    float speed = 0;  // taken by a train nobody may drive as it passes; 0: none
    uint32_t flags = 0;
    int next = -1, prev = -1, branch = -1;
};

class Path {
public:
    std::vector<Node> nodes;

    int find(int entity) const {
        for (size_t i = 0; i < nodes.size(); ++i)
            if (nodes[i].entity == entity) return static_cast<int>(i);
        return -1;
    }
    // Node `from` leads to `to` (its "target", or its "altpath"). A branch that names its own
    // alternative as the one before it does not count ([SDK] SetPrevious).
    void link(int from, int to, bool branch) {
        if (from < 0 || to < 0 || from == to) return;
        (branch ? nodes[static_cast<size_t>(from)].branch : nodes[static_cast<size_t>(from)].next) = to;
        if (nodes[static_cast<size_t>(to)].branch != from) nodes[static_cast<size_t>(to)].prev = from;
    }
    int next(int n) const {
        const Node& a = nodes[static_cast<size_t>(n)];
        return a.branch >= 0 && (a.flags & kAlternate) && !(a.flags & kBranchReverse) ? a.branch : a.next;
    }
    int previous(int n) const {
        const Node& a = nodes[static_cast<size_t>(n)];
        return a.branch >= 0 && (a.flags & kAlternate) && (a.flags & kBranchReverse) ? a.branch : a.prev;
    }
    int toward(int n, bool forward) const { return forward ? next(n) : previous(n); }
    // -1 when there is none, or (with `test`) it is switched off.
    int open(int n, bool test) const { return n < 0 || (test && (nodes[static_cast<size_t>(n)].flags & kDisabled)) ? -1 : n; }

    // Where something at `at`, past node `from`, is after `dist` more units (backwards when below 0),
    // and the last node it passed; *after the one to come. -1 at the path's end: `at` is the end then.
    int look_ahead(int from, float at[3], float dist, int* after) const {
        const float whole = dist;
        const bool forward = dist >= 0;
        dist = fabsf(dist);
        float cur[3] = {at[0], at[1], at[2]};
        int n = from;
        while (dist > 0) {
            const int to = open(toward(n, forward), true);
            if (to < 0) return -1;
            const float* p = nodes[static_cast<size_t>(to)].at;
            const float d[3] = {p[0] - cur[0], p[1] - cur[1], p[2] - cur[2]};
            const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (len == 0 && open(toward(to, forward), true) < 0) {
                // On the last node. The game's comparison never holds when it runs backwards; kept.
                if (after) *after = -1;
                return dist == whole ? -1 : to;
            }
            if (len > dist) {
                for (int a = 0; a < 3; ++a) at[a] = cur[a] + d[a] * (dist / len);
                if (after) *after = toward(n, forward);
                return n;
            }
            dist -= len;
            n = to;
            for (int a = 0; a < 3; ++a) at[a] = cur[a] = p[a];
        }
        if (after) *after = toward(n, forward);
        return n;
    }
};

// What a train does to the world. A node is told it was passed before the train takes its speed.
struct Events {
    virtual void passed(int node) = 0;  // its OnPass
    virtual void started() {}           // the train's OnStart

protected:
    ~Events() = default;
};

class Train {
public:
    // Keys.
    float max_speed = kDefaultSpeed;  // "startspeed"
    float height = 0;                 // "height": it runs this far above its path
    int velocity_type = 0;            // 0 at once, 1 blends from one node's speed to the next's, 2 eases
    bool manual = false;              // "ManualSpeedChanges"
    float accel = 0, decel = 0;       // "ManualAccelSpeed", "ManualDecelSpeed"
    uint32_t flags = 0;
    // State.
    float at[3] = {0, 0, 0};  // its origin
    float vel[3] = {0, 0, 0};
    float speed = 0;          // below 0: backwards
    int node = -1;            // the last one passed

    bool moving() const { return speed != 0 || left_ >= 0; }

    // The map starts: it goes to its first node ("target").
    void place(const Path& path, int first, Events& ev) {
        node = first;
        if (node < 0) return;
        memcpy(at, path.nodes[static_cast<size_t>(node)].at, sizeof at);
        at[2] += height;
        arrive(path, node, ev);
        if (speed != 0) next(path, 0, ev);
    }

    // [SDK] the inputs.
    void start(const Path& path, bool forward, Events& ev) {
        turn(path, forward);
        set_speed(path, max_speed, false, ev);
    }
    void toggle(const Path& path, Events& ev) { set_speed(path, speed == 0 ? max_speed : 0.f, false, ev); }
    void resume(const Path& path, Events& ev) {
        speed = old_;
        ev.started();
        next(path, 0, ev);
    }
    void reverse(const Path& path, Events& ev) {
        turn(path, dir_ != 1.f);
        set_speed(path, speed, false, ev);
    }
    void stop() {
        vel[0] = vel[1] = vel[2] = 0;
        old_ = speed;
        speed = 0;
    }
    // SetSpeed: a share of the most, 0..1. SetSpeedReal: units a second. SetSpeedDir: a share, below 0
    // backwards; SetSpeedDirAccel the same, by and by.
    void set_share(const Path& path, float s, Events& ev) { set_speed(path, max_speed * clamp01(s), false, ev); }
    void set_real(const Path& path, float s, Events& ev) { set_speed(path, s < 0 ? 0.f : s > max_speed ? max_speed : s, false, ev); }
    void set_directed(const Path& path, float s, bool by_and_by, Events& ev) {
        turn(path, s >= 0);
        set_speed(path, max_speed * clamp01(fabsf(s)), by_and_by, ev);
    }

    // One tick: where it wants to be after `dt`. The caller moves it (moved) unless something is in the way.
    void think(const Path& path, float dt, Events& ev) {
        if (left_ < 0 && speed != 0) next(path, dt, ev);
    }
    // How long this tick moves it: `dt`, or what is left to the path's end.
    float step(float dt) const { return left_ >= 0 && left_ < dt ? left_ : dt; }
    void moved(const Path& path, float t, Events& ev) {
        for (int a = 0; a < 3; ++a) at[a] += vel[a] * t;
        if (left_ < 0) return;
        left_ -= t;
        if (left_ > 1e-6f) return;
        left_ = -1.f;
        dead_end(path, ev);
    }

private:
    float dir_ = 1.f, old_ = 0, want_ = 0;
    float left_ = -1.f;       // seconds to the path's end once it is within reach; -1: not there yet
    bool by_and_by_ = false;  // it speeds up or slows down to want_

    static float clamp01(float s) { return s < 0 ? 0.f : s > 1.f ? 1.f : s; }

    // Turning round, the node it came from is the one it now heads for.
    void turn(const Path& path, bool forward) {
        const float d = forward ? 1.f : -1.f;
        if (d == dir_) return;
        if (node >= 0) {
            const int n = forward ? path.previous(node) : path.next(node);
            if (n >= 0) node = n;
        }
        dir_ = d;
    }

    void set_speed(const Path& path, float s, bool by_and_by, Events& ev) {
        by_and_by_ = by_and_by;
        const float old = speed;
        if (by_and_by) {
            want_ = fabsf(s) * dir_;
            if (speed == 0 && want_ != 0) speed = kNudge;
            ev.started();
            next(path, 0, ev);
            return;
        }
        speed = fabsf(s) * dir_;
        if (speed == old) return;
        if (speed == 0) {
            stop();  // which remembers the 0: a Resume after a SetSpeed 0 does nothing
            return;
        }
        if (old == 0) ev.started();
        next(path, 0, ev);
    }

    void arrive(const Path& path, int n, Events& ev) {
        ev.passed(n);
        const Node& a = path.nodes[static_cast<size_t>(n)];
        if (a.flags & kDisableTrain) flags |= kNoControl;
        if ((flags & kNoControl) && a.speed != 0) set_speed(path, a.speed, false, ev);
    }

    void aim(const float to[3]) {
        float d[3] = {to[0] - at[0], to[1] - at[1], to[2] - at[2]};
        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float k = len > 0 ? fabsf(speed) / len : 0.f;
        for (int a = 0; a < 3; ++a) vel[a] = d[a] * k;
    }

    void blend(const Path& path, int from, int to, float dt) {
        if (by_and_by_) {
            const float by = (fabsf(want_) > fabsf(speed) ? accel : decel) * dt;
            speed = want_ > speed ? fminf(want_, speed + by) : fmaxf(want_, speed - by);
            return;
        }
        if (from < 0 || to < 0) return;
        const Node &a = path.nodes[static_cast<size_t>(from)], &b = path.nodes[static_cast<size_t>(to)];
        const float s0 = a.speed != 0 ? a.speed : speed, s1 = b.speed != 0 ? b.speed : s0;
        if (s0 == s1) {
            speed = dir_ * s0;
            return;
        }
        float len = 0, gone = 0;
        for (int k = 0; k < 3; ++k) {
            len += (b.at[k] - a.at[k]) * (b.at[k] - a.at[k]);
            gone += (at[k] - a.at[k]) * (at[k] - a.at[k]);
        }
        if (len <= 0) return;
        float p = sqrtf(gone / len);
        if (velocity_type == 2) p = p * p * (3.f - 2.f * p);
        speed = dir_ * (s0 * (1.f - p) + s1 * p);
    }

    void next(const Path& path, float dt, Events& ev) {
        if (speed == 0) return;
        if (node < 0) {  // lost its path
            speed = 0;
            return;
        }
        float ahead[3] = {at[0], at[1], at[2] - height};
        int after = -1;
        int n = path.look_ahead(node, ahead, speed * kLook, &after);
        if (manual && (speed < 0) != (want_ < 0) && n < 0) n = node;
        ahead[2] += height;
        left_ = -1.f;
        if (n >= 0) {
            if (velocity_type == 1 || velocity_type == 2) blend(path, n, after, dt);
            aim(ahead);
            if (n != node) {
                node = n;
                arrive(path, n, ev);
                const int to = path.next(n);
                if (to >= 0 && (path.nodes[static_cast<size_t>(to)].flags & kTeleport)) memcpy(at, path.nodes[static_cast<size_t>(to)].at, sizeof at);
            }
            return;
        }
        // The end is within reach. The game scales the way there by the signed speed, so one that
        // runs backwards goes as far away from it again, and stops up to two look-aheads short; kept.
        float d[3] = {ahead[0] - at[0], ahead[1] - at[1], ahead[2] - at[2]};
        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        old_ = speed;
        speed = 0;
        if (len > 0) {
            for (int a = 0; a < 3; ++a) vel[a] = d[a] * (old_ / len);
            left_ = len / fabsf(old_);
        } else {
            dead_end(path, ev);
        }
    }

    void dead_end(const Path& path, Events& ev) {
        vel[0] = vel[1] = vel[2] = 0;
        int n = node;
        // It may have stopped a few nodes early: the last one is told.
        for (size_t guard = 0; n >= 0 && guard < path.nodes.size(); ++guard) {
            const int to = path.open(path.toward(n, old_ >= 0), true);
            if (to < 0) break;
            n = to;
        }
        if (n >= 0) ev.passed(n);
    }
};

}  // namespace track
