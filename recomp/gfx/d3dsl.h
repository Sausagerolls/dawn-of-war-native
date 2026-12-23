// Direct3D 9 shader bytecode (models 2.0 and 3.0) to Metal Shading Language or GLSL ES 3.00.
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct { uint8_t reg, usage, index; } SlInput;
typedef struct {
  int pixel, major, input_count; SlInput input[16];   // vertex attributes, by v# register
  uint8_t sampler[16];                                 // 0 unused, 2 = 2D, 3 = cube, 4 = volume
  int float_count;                                     // float constants the shader can read
  char error[128];
} SlInfo;
// Bindings: buffer 16 float constants, 17 integer constants, 18 booleans, 19 SlState; texture n and sampler n.
// int_inputs has bit n set when v# is fed by an unnormalised integer format, and bit n + 16 too when that format is signed. Returns length, or 0 with info->error set.
size_t sl_translate(const uint32_t *code, size_t words, const char *name, uint32_t int_inputs, char *out, size_t cap, SlInfo *info);
extern const char sl_prelude[];
// The same as GLSL ES 3.00. Attribute locations are v# numbers; bit n of `bgra` is set when v# is fed by a D3DCOLOR. Constants sit in the
// uniform block "Block": state (half pixel, alpha function, alpha reference), 16 booleans, 16 ivec4, then float_count vec4. Samplers are tex0 to tex15.
// The picture is drawn with its first row at the bottom, so rows in memory are in Direct3D's order.
size_t sl_translate_gl(const uint32_t *code, size_t words, uint32_t bgra, char *out, size_t cap, SlInfo *info);
extern const char sl_prelude_gl[];
