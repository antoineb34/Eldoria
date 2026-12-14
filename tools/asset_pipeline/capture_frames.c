/* Experiment-only SDL camera input and framebuffer capture for stock ElClient. */
#include <GL/gl.h>
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void orbit(float yaw_input, float pitch_input, float zoom) {
    SDL_Event event;
    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_MOUSE_WHEEL;
    event.wheel.y = zoom;
    SDL_PushEvent(&event);

    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    event.button.button = SDL_BUTTON_MIDDLE;
    SDL_PushEvent(&event);

    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.xrel = yaw_input;
    event.motion.yrel = pitch_input;
    SDL_PushEvent(&event);

    memset(&event, 0, sizeof(event));
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.button = SDL_BUTTON_MIDDLE;
    SDL_PushEvent(&event);
}

static void save(SDL_Window *window, const char *filename) {
    int width, height;
    if (!SDL_GetWindowSizeInPixels(window, &width, &height) || width < 1 || height < 1) {
        return;
    }
    void (*read_pixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) =
        (void *)SDL_GL_GetProcAddress("glReadPixels");
    void (*pixel_store)(GLenum, GLint) = (void *)SDL_GL_GetProcAddress("glPixelStorei");
    void (*get_integer)(GLenum, GLint *) = (void *)SDL_GL_GetProcAddress("glGetIntegerv");
    if (!read_pixels || !pixel_store || !get_integer) {
        return;
    }

    const size_t row_size = (size_t)width * 3;
    unsigned char *pixels = malloc(row_size * (size_t)height);
    if (!pixels) {
        return;
    }
    GLint alignment;
    get_integer(GL_PACK_ALIGNMENT, &alignment);
    pixel_store(GL_PACK_ALIGNMENT, 1);
    read_pixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels);
    pixel_store(GL_PACK_ALIGNMENT, alignment);

    FILE *output = fopen(filename, "wb");
    if (output) {
        fprintf(output, "P6\n%d %d\n255\n", width, height);
        for (int row = height - 1; row >= 0; --row) {
            fwrite(pixels + (size_t)row * row_size, 1, row_size, output);
        }
        fclose(output);
    }
    free(pixels);
}

bool SDL_GL_SwapWindow(SDL_Window *window) {
    static bool (*swap_window)(SDL_Window *);
    static FILE *views;
    static char name[64];
    static int delay;
    static float yaw;
    static float elevation = 31.51268f;
    static float distance = 12.f;
    const float degrees_per_pixel = 0.2864788976f;
    if (!swap_window) {
        swap_window = dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
        views = fopen("asset-pipeline-views.txt", "r");
    }
    if (delay > 0) {
        --delay;
        return swap_window(window);
    }
    if (name[0]) {
        char filename[72];
        snprintf(filename, sizeof(filename), "%s.ppm", name);
        save(window, filename);
        name[0] = '\0';
    }
    float next_yaw, next_elevation, next_distance;
    if (views && fscanf(views, "%63s %f %f %f", name, &next_yaw, &next_elevation, &next_distance) == 4) {
        orbit((yaw - next_yaw) / degrees_per_pixel, (elevation - next_elevation) / degrees_per_pixel,
              (distance - next_distance) / 1.5f);
        yaw = next_yaw;
        elevation = next_elevation;
        distance = next_distance;
        delay = 2;
    } else {
        if (views) {
            fclose(views);
            views = NULL;
        }
        SDL_Event quit;
        memset(&quit, 0, sizeof(quit));
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit);
    }
    return swap_window(window);
}
