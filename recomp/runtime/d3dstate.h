// Constants and the state of IDirect3DDevice9, shared by the graphics backends.
#pragma once
#include "com.h"
#include "d3dsl.h"
#include "touch.h"
#include "window.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#define F(n) static u32 n(Cpu *c)
enum { INVALIDCALL = 0x8876086c, NOTAVAILABLE = 0x8876086a, FRAMES = 3 };
enum { TEXTURE = 1, CUBE, VOLUME, SURFACE, VOLSURF, VBUF, IBUF, DECL, VSHADER, PSHADER, QUERY, BLOCK };
typedef struct { u16 stream, offset; u8 type, method, usage, index; } Element;

// ---- state is a flat array of words, so state blocks are a copy plus a mask
enum { RS = 0, SAMP = RS + 256, TSS = SAMP + 20 * 16, TEX = TSS + 8 * 33, VS = TEX + 20, PS, DCL, FVF, IB, STREAM, VF = STREAM + 16 * 4, VI = VF + 1024, VB = VI + 64, PF = VB + 16, PI_ = PF + 896, PB = PI_ + 64, VIEW = PB + 16, SCISSOR = VIEW + 6, CLIP = SCISSOR + 4, XF = CLIP + 24, MATERIAL = XF + 14 * 16, LIGHTS = MATERIAL + 17, LIGHTON = LIGHTS + 8 * 26, WORDS = LIGHTON + 8 };
// XF holds the view, projection, eight texture and four world matrices.
typedef struct { u32 w[WORDS]; u8 on[WORDS]; } State;
static u32 cur[WORDS]; static State *rec;

