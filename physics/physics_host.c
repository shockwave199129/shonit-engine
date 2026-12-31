// The C half of the `physics` package: a thin layer over Box3D.
//
// The game's entities hold everything there is to know. Each step they arrive here as a list of
// numbers, Box3D moves them, and the list goes back. What Box3D holds between steps is only a copy, so
// restarting a level or loading a saved game needs nothing special: whatever no longer matches the
// list is made anew.

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "box3d/box3d.h"

// The same order as World.to_physics in engine/entity.blood.
enum {
    NUMBER = 0, MADE, HOW, SHAPE, SIZE, OFFSET = SIZE + 3, POS = OFFSET + 3, ROT = POS + 3, VEL = ROT + 4, SPIN = VEL + 3,
    WEIGHT = SPIN + 3, BOUNCE, GRIP, TRAVELS, GROUNDED, LANDED, EACH = 32,
};
enum { SOLID = 1, MOVER = 2, LOOSE = 3 };
enum { BOX = 0, BALL = 1, TUBE = 2 };
#define HIT_FLOATS 6
#define STEP (1.0f / 60.0f)
// Movers pass through each other's and their own bodies, but nothing else.
#define THINGS 1ull
#define MOVERS 2ull
#define RAYS 4ull

typedef struct { bool used, seen; b3BodyId body; float last[EACH]; } Copy;

static struct {
    b3WorldId world;
    bool open, ground;
    b3BodyId floor;
    Copy *copies;
    int room;
    const char *why;
} P;

static b3Vec3 vec(const float *v) { return (b3Vec3){ v[0], v[1], v[2] }; }
static void put(float *to, b3Vec3 v) { to[0] = v.x, to[1] = v.y, to[2] = v.z; }
static b3Quat quat(const float *q) { return (b3Quat){ { q[0], q[1], q[2] }, q[3] }; }

void physics_close(void) {
    if (P.open) b3DestroyWorld(P.world);
    free(P.copies);
    memset(&P, 0, sizeof P);
}

static void drop(Copy *c) {
    if (c->used && b3Body_IsValid(c->body)) b3DestroyBody(c->body);
    c->used = false;
}

// The capsule a mover bumps with. It ends a little above the feet, so that steps can pass under it.
#define STEP_UP 0.35f
static b3Capsule pill(const float *r) {
    float radius = 0.5f * fminf(r[SIZE], r[SIZE + 2]), high = r[SIZE + 1];
    float up = fminf(STEP_UP, high * 0.3f);
    radius = fminf(radius, (high - up) * 0.499f);
    return (b3Capsule){
        { r[OFFSET], r[OFFSET + 1] + up + radius, r[OFFSET + 2] },
        { r[OFFSET], r[OFFSET + 1] + high - radius, r[OFFSET + 2] }, radius,
    };
}

static bool make(Copy *c, const float *r) {
    int how = (int)r[HOW], shape = (int)r[SHAPE];
    b3BodyDef body = b3DefaultBodyDef();
    body.type = how == LOOSE ? b3_dynamicBody : how == MOVER || r[TRAVELS] > 0 ? b3_kinematicBody : b3_staticBody;
    body.position = vec(r + POS);
    body.rotation = b3NormalizeQuat(quat(r + ROT));
    if (how == LOOSE) body.linearVelocity = vec(r + VEL), body.angularVelocity = vec(r + SPIN);
    body.userData = (void *)(intptr_t)(int)r[NUMBER];
    // Nothing should spin for ever.
    body.angularDamping = shape == BOX ? 0.05f : 0.3f;
    body.linearDamping = 0.02f;
    c->body = b3CreateBody(P.world, &body);
    b3ShapeDef def = b3DefaultShapeDef();
    def.baseMaterial.friction = r[GRIP];
    def.baseMaterial.restitution = r[BOUNCE];
    def.baseMaterial.rollingResistance = 0.02f;
    def.enableHitEvents = how == LOOSE;
    def.filter.categoryBits = how == MOVER ? MOVERS : THINGS;
    // A mover does its own bumping. Its body is only here to be found by rays.
    def.filter.maskBits = how == MOVER ? RAYS : ~0ull;
    float x = r[SIZE], y = r[SIZE + 1], z = r[SIZE + 2];
    b3Vec3 centre = { r[OFFSET], r[OFFSET + 1] + y * 0.5f, r[OFFSET + 2] };
    float volume = x * y * z;
    if (shape == BALL) volume = 0.5235988f * x * x * x;
    if (shape == TUBE) volume = 0.7853982f * x * x * y;
    def.density = r[WEIGHT] / fmaxf(volume, 1e-6f);
    if (how == MOVER) {
        b3Capsule p = pill(r);
        b3CreateCapsuleShape(c->body, &def, &p);
    } else if (shape == BALL) {
        b3CreateSphereShape(c->body, &def, &(b3Sphere){ { centre.x, r[OFFSET + 1] + x * 0.5f, centre.z }, x * 0.5f });
    } else if (shape == TUBE) {
        b3HullData *hull = b3CreateCylinder(y, x * 0.5f, 0.0f, 16);
        if (!hull) return false;
        // Its underside is at 0, as an entity's is.
        b3CreateTransformedHullShape(c->body, &def, hull, (b3Transform){ vec(r + OFFSET), b3Quat_identity }, (b3Vec3){ 1, 1, 1 });
        b3DestroyHull(hull);
    } else {
        b3BoxHull hull = b3MakeOffsetBoxHull(x * 0.5f, y * 0.5f, z * 0.5f, centre);
        b3CreateHullShape(c->body, &def, &hull.base);
    }
    c->used = true;
    return true;
}

static bool differs(const float *a, const float *b, int from, int count) { return memcmp(a + from, b + from, (size_t)count * sizeof(float)) != 0; }

// ---- Walking ----

typedef struct { b3BodyId self, body; b3Pos point; b3Vec3 normal; float fraction; bool hit; } Seen;

static float nearest(b3ShapeId shape, b3Pos point, b3Vec3 normal, float fraction, uint64_t material, int triangle, int child, void *context) {
    (void)material, (void)triangle, (void)child;
    Seen *s = context;
    b3BodyId body = b3Shape_GetBody(shape);
    if (B3_ID_EQUALS(body, s->self)) return -1.0f;
    s->body = body;
    s->point = point;
    s->normal = normal;
    s->fraction = fraction;
    s->hit = true;
    return fraction;
}

// The upward part of the steepest ground that can be stood on, which is 50 degrees.
#define WALKABLE 0.64f
#define PLANES 16
typedef struct { b3CollisionPlane planes[PLANES]; b3BodyId bodies[PLANES]; b3Vec3 points[PLANES]; int count; } Walls;

static bool gather(b3ShapeId shape, const b3PlaneResult *found, int count, void *context) {
    Walls *w = context;
    for (int i = 0; i < count && w->count < PLANES; i++) {
        b3Plane p = found[i].plane;
        // What is too steep to stand on is a wall. Otherwise walking against it would lift the mover up.
        float level = sqrtf(p.normal.x * p.normal.x + p.normal.z * p.normal.z);
        if (p.normal.y > 0 && p.normal.y < WALKABLE && level > 0.1f) {
            p.normal = (b3Vec3){ p.normal.x / level, 0, p.normal.z / level };
            p.offset /= level;
        }
        w->planes[w->count] = (b3CollisionPlane){ .plane = p, .pushLimit = FLT_MAX, .clipVelocity = true };
        w->bodies[w->count] = b3Shape_GetBody(shape);
        w->points[w->count++] = found[i].point;
    }
    return true;
}

// Shoves a loose body so that it gives way to a mover of this speed, as far as the mover is strong enough.
static void shove(b3BodyId body, b3Pos point, b3Vec3 way, b3Vec3 speed, float strength) {
    b3Vec3 arm = b3SubPos(point, b3Body_GetWorldCenter(body)), turn = b3Cross(arm, way);
    float k = b3Body_GetInverseMass(body) + b3Dot(turn, b3MulMV(b3Body_GetWorldInverseRotationalInertia(body), turn));
    b3Vec3 now = b3Add(b3Body_GetLinearVelocity(body), b3Cross(b3Body_GetAngularVelocity(body), arm));
    float need = b3Dot(b3Sub(speed, now), way);
    if (need <= 0 || k <= 0) return;
    b3Body_ApplyLinearImpulse(body, b3MulSV(fminf(need / k, strength * STEP), way), point, true);
}

static bool is_loose(b3BodyId body) { return b3Body_IsValid(body) && b3Body_GetType(body) == b3_dynamicBody; }

static void walk(Copy *c, float *r, float gravity) {
    const b3QueryFilter filter = { .categoryBits = THINGS, .maskBits = THINGS };
    b3Capsule body = pill(r);
    b3Vec3 v = vec(r + VEL);
    b3Pos at = vec(r + POS);
    bool stood = r[GROUNDED] > 0, jumps = v.y > 0.1f;
    // Pushing with one's whole weight, more or less.
    float strength = r[WEIGHT] * 14.0f, foot = body.center1.y - r[OFFSET + 1];
    v.y = fmaxf(v.y - gravity * STEP, -60.0f);

    // Feels for the ground with a ball. While standing it reaches further down, to follow stairs and slopes.
    float ball = body.radius * 0.7f;
    b3Vec3 from = body.center1;
    float reach = foot - ball + (stood && !jumps ? STEP_UP : fmaxf(-v.y * STEP, 0.0f) + 0.01f);
    Seen ground = { .self = c->body };
    if (!jumps) b3World_CastShape(P.world, at, &(b3ShapeProxy){ &from, 1, ball }, (b3Vec3){ 0, -reach, 0 }, filter, nearest, &ground);
    b3Vec3 carried = { 0 };
    float rise = 0;
    bool stands = ground.hit && ground.normal.y > WALKABLE;
    if (stands) {
        carried = b3Body_GetWorldPointVelocity(ground.body, ground.point);
        // Where the feet should be, reached quickly but not in one jerk when climbing a step.
        float height = at.y + from.y - ground.fraction * reach - ball - (at.y + r[OFFSET + 1]);
        rise = height > 0.02f ? height * 0.35f : height;
        r[LANDED] = !stood && v.y < -3.0f ? -v.y : 0.0f;
        v.y = 0;
        if (is_loose(ground.body)) {
            // Its weight rests on what it stands on, which does not carry it away in return.
            b3Body_ApplyLinearImpulse(ground.body, (b3Vec3){ 0, -r[WEIGHT] * gravity * STEP * 0.5f, 0 }, ground.point, true);
        }
    } else {
        r[LANDED] = 0;
        // Too steep to stand on, so it slides down.
        if (ground.hit) v = b3Sub(v, b3MulSV(fminf(b3Dot(v, ground.normal), 0.0f), ground.normal));
    }
    r[GROUNDED] = stands ? 1.0f : 0.0f;

    b3Vec3 whole = b3Add(v, carried);
    b3Pos target = { at.x + whole.x * STEP, at.y + whole.y * STEP + rise, at.z + whole.z * STEP };
    Walls walls;
    for (int i = 0; i < 5; i++) {
        walls.count = 0;
        b3World_CollideMover(P.world, at, &body, filter, gather, &walls);
        b3PlaneSolverResult way = b3SolvePlanes(b3SubPos(target, at), walls.planes, walls.count);
        float free = b3World_CastMover(P.world, at, &body, way.delta, filter, NULL, NULL);
        b3Vec3 by = b3MulSV(free, way.delta);
        at = b3Add(at, by);
        if (b3LengthSquared(by) < 0.0001f * 0.0001f) break;
    }
    for (int i = 0; i < walls.count; i++) {
        if (is_loose(walls.bodies[i])) shove(walls.bodies[i], b3Add(at, walls.points[i]), b3Neg(walls.planes[i].plane.normal), whole, strength);
    }
    b3Vec3 left = b3ClipVector(v, walls.planes, walls.count);
    // Bumping its head ends a jump. Sideways, the game decides the speed anew each step.
    v.y = fminf(v.y, left.y > 0 || v.y <= 0 ? v.y : 0.0f);
    put(r + POS, at);
    put(r + VEL, v);
    b3Body_SetTransform(c->body, at, quat(r + ROT));
}

// ---- The step ----

static bool begin(bool ground, float gravity) {
    if (!P.open) {
        b3WorldDef def = b3DefaultWorldDef();
        P.world = b3CreateWorld(&def);
        if (!b3World_IsValid(P.world)) return P.why = "the physics could not start", false;
        P.open = true;
    }
    if (ground != P.ground) {
        if (P.ground) b3DestroyBody(P.floor);
        if (ground) {
            b3BodyDef body = b3DefaultBodyDef();
            body.userData = (void *)(intptr_t)-1;
            P.floor = b3CreateBody(P.world, &body);
            b3ShapeDef def = b3DefaultShapeDef();
            def.filter.categoryBits = THINGS;
            b3BoxHull slab = b3MakeOffsetBoxHull(2000, 10, 2000, (b3Vec3){ 0, -10, 0 });
            b3CreateHullShape(P.floor, &def, &slab.base);
        }
        P.ground = ground;
    }
    b3World_SetGravity(P.world, (b3Vec3){ 0, -gravity, 0 });
    return true;
}

// Whether a body is still what the record says, apart from where it is.
static bool matches(const Copy *c, const float *r) {
    return c->used && !differs(r, c->last, NUMBER, POS) && !differs(r, c->last, WEIGHT, GROUNDED - WEIGHT) && b3Body_IsValid(c->body);
}

// Moves everything by one step. `records` holds EACH numbers for every entity with a body and is
// changed in place. Returns how many hits were written to `hits`, 6 numbers each: the two entities (-1
// for the ground), where, and how fast. Returns -1 when it cannot go on.
int32_t physics_step(float *records, size_t len, float gravity, int32_t ground, float *hits, size_t hit_len) {
    if (len % EACH != 0) return P.why = "physics_step needs whole records", -1;
    for (size_t i = 0; i < len; i++) if (!isfinite(records[i])) return P.why = "an entity has a place, size or speed that is not a number", -1;
    size_t count = len / EACH;
    // With nothing left from before, this is another level. Starting afresh makes the same level always
    // go the same way.
    bool known = false;
    for (size_t i = 0; i < count && !known; i++) {
        int n = (int)records[i * EACH];
        known = n >= 0 && n < P.room && matches(&P.copies[n], records + i * EACH);
    }
    if (!known) physics_close();
    if (!begin(ground != 0, gravity)) return -1;
    for (int i = 0; i < P.room; i++) P.copies[i].seen = false;
    for (size_t i = 0; i < count; i++) {
        float *r = records + i * EACH;
        int n = (int)r[NUMBER];
        if (n < 0 || n > 1000000) return P.why = "too many entities", -1;
        if (n >= P.room) {
            int room = (n + 1) * 2;
            Copy *more = realloc(P.copies, (size_t)room * sizeof(Copy));
            if (!more) return P.why = "there is not enough memory", -1;
            memset(more + P.room, 0, (size_t)(room - P.room) * sizeof(Copy));
            P.copies = more;
            P.room = room;
        }
        Copy *c = &P.copies[n];
        c->seen = true;
        // Anything about what it is, rather than where, means a new body.
        if (!matches(c, r)) drop(c);
        if (!c->used) {
            if (!make(c, r)) return P.why = "a body could not be made", -1;
            continue;
        }
        int how = (int)r[HOW];
        if (how == MOVER) continue;
        if (differs(r, c->last, POS, 7)) {
            if (r[TRAVELS] > 0) {
                b3Body_SetTargetTransform(c->body, (b3WorldTransform){ vec(r + POS), b3NormalizeQuat(quat(r + ROT)) }, STEP, true);
            } else {
                b3Body_SetTransform(c->body, vec(r + POS), b3NormalizeQuat(quat(r + ROT)));
                if (how == LOOSE) b3Body_SetAwake(c->body, true);
            }
        } else if (r[TRAVELS] > 0) {
            b3Body_SetLinearVelocity(c->body, b3Vec3_zero);
            b3Body_SetAngularVelocity(c->body, b3Vec3_zero);
        }
        if (how == LOOSE && differs(r, c->last, VEL, 6)) {
            b3Body_SetAwake(c->body, true);
            b3Body_SetLinearVelocity(c->body, vec(r + VEL));
            b3Body_SetAngularVelocity(c->body, vec(r + SPIN));
        }
    }
    for (int i = 0; i < P.room; i++) if (P.copies[i].used && !P.copies[i].seen) drop(&P.copies[i]);
    for (size_t i = 0; i < count; i++) if ((int)records[i * EACH + HOW] == MOVER) walk(&P.copies[(int)records[i * EACH]], records + i * EACH, gravity);
    b3World_Step(P.world, STEP, 4);
    for (size_t i = 0; i < count; i++) {
        float *r = records + i * EACH;
        Copy *c = &P.copies[(int)r[NUMBER]];
        // A sleeping body has not moved, and keeping its numbers the same lets it sleep on.
        if ((int)r[HOW] == LOOSE && b3Body_IsAwake(c->body)) {
            b3Quat q = b3Body_GetRotation(c->body);
            put(r + POS, b3Body_GetPosition(c->body));
            put(r + ROT, q.v);
            r[ROT + 3] = q.s;
            put(r + VEL, b3Body_GetLinearVelocity(c->body));
            put(r + SPIN, b3Body_GetAngularVelocity(c->body));
        }
        memcpy(c->last, r, sizeof c->last);
    }
    b3ContactEvents events = b3World_GetContactEvents(P.world);
    int32_t found = 0;
    for (int i = 0; i < events.hitCount && (size_t)(found + 1) * HIT_FLOATS <= hit_len; i++) {
        const b3ContactHitEvent *e = &events.hitEvents[i];
        if (!b3Shape_IsValid(e->shapeIdA) || !b3Shape_IsValid(e->shapeIdB)) continue;
        float *h = hits + found++ * HIT_FLOATS;
        h[0] = (float)(intptr_t)b3Body_GetUserData(b3Shape_GetBody(e->shapeIdA));
        h[1] = (float)(intptr_t)b3Body_GetUserData(b3Shape_GetBody(e->shapeIdB));
        put(h + 2, e->point);
        h[5] = e->approachSpeed;
    }
    return found;
}

// Looks along a line. `line` is where from and how far each way. Writes how far along (0 to 1), where,
// which way the surface faces and which entity (-1 for the ground). Returns 0 when nothing is there.
int32_t physics_look(const float *line, size_t len, int32_t ignore, float *out, size_t out_len) {
    if (!P.open || len != 6 || out_len != 8) return 0;
    Seen s = { 0 };
    if (ignore >= 0 && ignore < P.room && P.copies[ignore].used) s.self = P.copies[ignore].body;
    b3World_CastRay(P.world, vec(line), vec(line + 3), (b3QueryFilter){ .categoryBits = RAYS, .maskBits = THINGS | MOVERS }, nearest, &s);
    if (!s.hit) return 0;
    out[0] = s.fraction;
    put(out + 1, s.point);
    put(out + 4, s.normal);
    out[7] = (float)(intptr_t)b3Body_GetUserData(s.body);
    return 1;
}

int32_t physics_error(uint8_t *out, size_t cap) {
    const char *why = P.why ? P.why : "";
    size_t n = strlen(why);
    if (n > cap) n = cap;
    memcpy(out, why, n);
    return (int32_t)n;
}
