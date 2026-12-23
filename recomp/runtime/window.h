#pragma once
void win_open(int w, int h, const char *title); void win_pump(void); void *win_layer(void); void win_size(int *w, int *h);
void user_post(unsigned msg, unsigned w, unsigned l);
extern char win_capture[512]; // when set, the next frame is written to this file
void win_script(void); void win_control(void);     // scripted input, see control.c
extern unsigned short win_extra_mode[2];          // a display mode that fits this screen, or 0
extern unsigned short win_screen[2];              // the screen's own pixels, when larger modes of its shape may be offered, or 0
void win_text(int on);                             // 0: no text box has the focus; else 1 + its height on the game's screen, from the top
// OpenGL only: the window to draw to, held until win_end. `last` is the window used before. On Android this waits while the app is in the background.
void *win_begin(void *last); void win_end(void);
