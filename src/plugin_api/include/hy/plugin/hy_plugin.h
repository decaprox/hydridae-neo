/* The C ABI of Hydridae plugins, version 2 (ADR-0014, 07-python-plugins-devices §2).
 *
 * Pure C: a plugin may be written in any language that can export C functions. Every structure
 * is plain data with the platform's C layout; any change of layout is a new version
 * (HY_ABI_VERSION), there are no size fields.
 *
 * Ownership: a value or string the host passes in is borrowed for the duration of the call. A
 * value the plugin passes to the host (emit, emit_async, save_state) is copied before the host
 * function returns. HyOwned strings of the plugin (ports_json, error) go back to its free_str.
 *
 * Threads: every call into the plugin comes from the scheduler thread, one at a time per node.
 * emit, post, error, set_status, schedule and cancel work only during such a call and on its
 * thread; emit_async works from any thread between on_start and the end of destroy. A plugin
 * stops its own threads in destroy: the library may be unloaded after the last destroy. */
#ifndef HY_PLUGIN_H
#define HY_PLUGIN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HY_ABI_VERSION 2u

/* Borrowed UTF-8 (or raw bytes for HY_BYTES), not NUL-terminated. */
typedef struct HyStr
{
    const uint8_t *ptr;
    size_t len;
} HyStr;

/* A string allocated by the plugin; the host hands it back to free_str. */
typedef struct HyOwned
{
    uint8_t *ptr;
    size_t len;
    size_t cap;
} HyOwned;

/* Value kinds: the variant numbers of hy::Value (02-core §2). */
enum {
    HY_BANG = 0,
    HY_BOOL = 1,
    HY_INT = 2,
    HY_FLOAT = 3,
    HY_QUANTITY = 4,
    HY_SYMBOL = 5,
    HY_STRING = 6,
    HY_LIST = 7,
    HY_DICT = 8,
    HY_ARRAY = 9,
    HY_WAVEFORM = 10,
    HY_DIGITAL = 11,
    HY_IMAGE = 12,
    HY_BYTES = 13,
    HY_TIMESTAMP = 14,
    HY_ERROR = 15
};

/* Array element kinds: hy::Array::Kind. HY_ARRAY_BOOL has one byte (0 or 1) per element. */
enum { HY_ARRAY_F64 = 0, HY_ARRAY_F32 = 1, HY_ARRAY_I64 = 2, HY_ARRAY_U8 = 3, HY_ARRAY_BOOL = 4 };

/* Pixel formats: hy::PixelFormat. */
enum {
    HY_PIXEL_GRAY8 = 0,
    HY_PIXEL_GRAY16 = 1,
    HY_PIXEL_RGB8 = 2,
    HY_PIXEL_BGR8 = 3,
    HY_PIXEL_RGBA8 = 4,
    HY_PIXEL_F32 = 5
};

typedef struct HyValue HyValue;

typedef struct HyList
{
    const HyValue *items;
    size_t len;
} HyList;

/* Keys are symbols, in ascending byte order. */
typedef struct HyDict
{
    const HyStr *keys;
    const HyValue *values;
    size_t len;
} HyDict;

/* `len` counts elements. */
typedef struct HyArray
{
    uint32_t kind;
    const void *data;
    size_t len;
} HyArray;

typedef struct HyWaveform
{
    int64_t t0_ns;
    double dt;  /* seconds */
    HyStr unit; /* len 0: no unit */
    HyArray samples;
} HyWaveform;

/* Annotations do not cross the boundary. */
typedef struct HyDigital
{
    int64_t t0_ns;
    double samplerate; /* Hz */
    const HyStr *channels;
    size_t channel_count;
    uint32_t unit_size; /* bytes per sample */
    const uint8_t *data;
    size_t len;
} HyDigital;

typedef struct HyImage
{
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
    int64_t timestamp_ns;
    uint64_t frame;
    const uint8_t *data;
    size_t len;
} HyImage;

struct HyValue
{
    uint32_t kind;
    union
    {
        bool b;
        int64_t i;
        double f;
        struct
        {
            double value;
            HyStr unit;
        } quantity;
        HyStr str; /* HY_SYMBOL, HY_STRING, HY_BYTES */
        HyList list;
        HyDict dict;
        HyArray array;
        const HyWaveform *waveform;
        const HyDigital *digital;
        const HyImage *image;
        int64_t timestamp_ns;
        struct
        {
            HyStr message;
            HyStr source; /* len 0: no source */
        } error;
    } u;
};

typedef struct HyHost
{
    uint32_t abi_version;
    void *ctx; /* the first argument of every function below */
    void (*emit)(void *ctx, uint32_t outlet, const HyValue *value);
    void (*post)(void *ctx, HyStr text);
    void (*error)(void *ctx, HyStr text);
    void (*set_status)(void *ctx, HyStr text);
    /* Calls on_timer(token) after `delay_ns` of logical time; returns the timer's id. */
    uint64_t (*schedule)(void *ctx, uint64_t delay_ns, uint64_t token);
    void (*cancel)(void *ctx, uint64_t timer);
    /* From any thread; false when the node or the engine is gone. */
    bool (*emit_async)(void *ctx, uint32_t outlet, const HyValue *value);
} HyHost;

/* What create fills in: the instance and its ports as JSON ({"inlets":[…],"outlets":[…]}), or an
 * error (instance NULL). */
typedef struct HyCreated
{
    void *instance;
    HyOwned ports_json;
    HyOwned error;
} HyCreated;

/* One node type. Functions marked optional may be NULL. */
typedef struct HyNodeType
{
    HyStr name;
    HyStr category;
    HyStr description;
    HyStr args;
    /* `host` lives until the end of destroy; `attrs` is a HY_DICT. */
    void (*create)(const HyHost *host, const HyValue *args, size_t nargs, const HyValue *attrs,
                   HyCreated *out);
    void (*on_start)(void *instance); /* optional */
    void (*on_input)(void *instance, uint32_t inlet, const HyValue *value);
    void (*on_timer)(void *instance, uint64_t token); /* optional */
    /* optional; true: applied in place, false: the node is recreated */
    bool (*on_attr)(void *instance, HyStr name, const HyValue *value);
    /* optional; calls put at most once with the state to carry to the next instance */
    void (*save_state)(void *instance, void *sink, void (*put)(void *sink, const HyValue *state));
    /* optional; called after create and before on_start of a recreated node */
    void (*load_state)(void *instance, const HyValue *state);
    void (*destroy)(void *instance);
} HyNodeType;

typedef struct HyPluginInfo
{
    uint32_t abi_version;
    HyStr name;
    HyStr version;
    size_t node_count;
    const HyNodeType *nodes;
    void (*free_str)(HyOwned s);
} HyPluginInfo;

/* Exported by the plugin:
 *   uint32_t hy_plugin_abi_version(void);
 *   const HyPluginInfo *hy_plugin_describe(void); */
typedef uint32_t (*HyAbiVersionFn)(void);
typedef const HyPluginInfo *(*HyDescribeFn)(void);

#ifdef __cplusplus
}
#endif

#endif /* HY_PLUGIN_H */
