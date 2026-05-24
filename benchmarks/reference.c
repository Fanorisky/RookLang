// Compiled twice, as C11 and C++20. Keep loop order and arithmetic identical
// to the Rook kernels. The C++ entity uses virtual dispatch through a leaf type.
#include <stdint.h>
#include <stdlib.h>
#ifdef __cplusplus
extern "C" {
#endif
int64_t beginSample(void);
void endSample(int64_t);
void* benchAlloc(size_t);
#ifdef __cplusplus
}
#endif

#if defined(MATRIX32) || defined(PARTICLES32) || defined(DYNAMIC32)
typedef float Real;
#else
typedef double Real;
#endif

typedef struct {
    double x, y, z;
} Vec3;
typedef struct {
    Real x, y, vx, vy;
} Particle;
typedef struct {
    int64_t value;
} Node;

typedef struct Tree {
    struct Tree *left, *right;
} Tree;

static int64_t fib(int64_t n) {
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}
static Tree* build(int depth) {
    Tree* tree = (Tree*)benchAlloc(sizeof(Tree));
    tree->left = depth ? build(depth - 1) : 0;
    tree->right = depth ? build(depth - 1) : 0;
    return tree;
}
static int64_t count(const Tree* tree) {
    return tree->left ? 1 + count(tree->left) + count(tree->right) : 1;
}
static void release(Tree* tree) {
    if (tree->left) {
        release(tree->left);
        release(tree->right);
    }
    free(tree);
}
static int64_t mix(int64_t x, int64_t y) {
    return (x * 31 + y) % 1000003;
}
#ifdef __cplusplus
struct Entity final {
    int64_t x, velocity;
    explicit Entity(int64_t seed) : x(0), velocity(seed) {}
    virtual void update(int64_t i) {
        velocity = (velocity * 3 + i) % 997;
        x += velocity;
    }
};
#else
typedef struct {
    int64_t x, velocity;
} Entity;
static void update(Entity* self, int64_t i) {
    self->velocity = (self->velocity * 3 + i) % 997;
    self->x += self->velocity;
}
#endif

int main(void) {
    int64_t n = beginSample();
#if defined(ARITHMETIC)
    for (int64_t i = 0; i < 400000; ++i)
        n = (n * 48271 + i) % 2147483647;
    endSample(n);
#elif defined(RECURSION)
    endSample(fib(28 + n % 3));
#elif defined(TREES)
    int64_t sum = 0;
    for (int64_t i = 0; i < n; ++i) {
        Tree* tree = build(14);
        sum += count(tree);
        release(tree);
    }
    endSample(sum);
#elif defined(VECTOR)
    Vec3 pos = {(double)n, n * 2.0, n * 3.0};
    const Vec3 delta = {0.125, n * 0.25, -0.75};
    for (int i = 0; i < 80000; ++i) {
        pos.x += delta.x;
        pos.y += delta.y;
        pos.z += delta.z;
    }
    endSample((int64_t)(pos.x + pos.y + pos.z));
#elif defined(PARTICLES) || defined(PARTICLES32)
    Particle p[2048];
    for (int i = 0; i < 2048; ++i) {
        Particle item = {(Real)i, (Real)n, (i % 11) * (Real)0.25, n * (Real)0.125};
        p[i] = item;
    }
    for (int tick = 0; tick < 128; ++tick) {
        for (int i = 0; i < 2048; ++i) {
            p[i].x += p[i].vx;
            p[i].y += p[i].vy;
            p[i].vy -= (Real)0.0625;
        }
    }
    double total = 0;
    for (int i = 0; i < 2048; ++i)
        total += p[i].x + p[i].y;
    endSample((int64_t)total);
#elif defined(DYNAMIC) || defined(DYNAMIC32)
    typedef struct {
        Real x, velocity;
    } Motion;
    int64_t count = 1024 + n * 32;
    Motion* bodies = (Motion*)benchAlloc(sizeof(Motion) * count);
    for (int64_t i = 0; i < count; ++i) {
        bodies[i].x = (Real)i;
        bodies[i].velocity = (i % 11) * (Real)0.25;
    }
    for (int tick = 0; tick < 96; ++tick)
        for (int64_t i = 0; i < count; ++i) {
            bodies[i].x += bodies[i].velocity;
            bodies[i].velocity -= (Real)0.0625;
        }
    double sum = 0;
    for (int64_t i = 0; i < count; ++i)
        sum += bodies[i].x;
    free(bodies);
    endSample((int64_t)sum);
#elif defined(ENTITY)
#ifdef __cplusplus
    Entity actor(n);
    for (int64_t i = 0; i < 200000; ++i)
        actor.update(i);
#else
    Entity actor = {0, n};
    for (int64_t i = 0; i < 200000; ++i)
        update(&actor, i);
#endif
    endSample(actor.x);
#elif defined(MATRIX) || defined(MATRIX32)
    Real a[1024], b[1024], c[1024];
    for (int i = 0; i < 1024; ++i) {
        a[i] = (Real)((i + n) % 29);
        b[i] = (Real)((i * n) % 17);
        c[i] = 0;
    }
    for (int step = 0; step < 8; ++step)
        for (int i = 0; i < 32; ++i)
            for (int k = 0; k < 32; ++k) {
                Real x = a[i * 32 + k];
                for (int j = 0; j < 32; ++j)
                    c[i * 32 + j] += x * b[k * 32 + j];
            }
    double total = 0;
    for (int i = 0; i < 1024; ++i)
        total += c[i];
    endSample((int64_t)total);
#elif defined(CALLS)
    for (int64_t i = 0; i < 200000; ++i)
        n = mix(n, i);
    endSample(n);
#elif defined(ALLOCATION) || defined(RETAINED)
    Node* live[128];
    for (int i = 0; i < 128; ++i) {
        live[i] = (Node*)benchAlloc(sizeof(Node));
        live[i]->value = n + i;
    }
    int64_t sum = 0;
#ifdef RETAINED
    Node* held = live[0];
#endif
    for (int i = 0; i < 50000; ++i) {
        int slot = i % 128;
        Node* old = live[slot];
        sum += old->value;
        live[slot] = (Node*)benchAlloc(sizeof(Node));
        live[slot]->value = old->value + 3;
#ifdef RETAINED
        if (old == held)
            ++sum;
        else
#endif
            free(old);
    }
    for (int i = 0; i < 128; ++i)
        free(live[i]);
#ifdef RETAINED
    sum += held->value;
    free(held);
#endif
    endSample(sum);
#elif defined(REPLAY)
    int64_t keys[] = {1, 1, 0, -1, 1, 0, 0, -1, -1, 1, -1, 0, 1, 1, 0, 0};
    int64_t x = n, speed = 0, score = 0;
    for (int tick = 0; tick < 200000; ++tick) {
        speed = (speed * 7 + keys[tick % 16] * 12) / 8;
        x += speed;
        if (x < 0) {
            x = 0;
            speed = 0;
        }
        if (x > 320) {
            x = 320;
            speed = 0;
        }
        if (x % 13 == 0) score += tick;
    }
    endSample(score + x);
#else
#error "Select a kernel"
#endif
}
