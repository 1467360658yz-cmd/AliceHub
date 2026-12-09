/* Exercise the real macOS core-profile context and all shipped GLSL files. */
#include <SDL.h>
#include <OpenGL/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
    SDL_Window *win = SDL_CreateWindow("AliceHub graphics check", 0, 0, 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    SDL_GLContext ctx = win ? SDL_GL_CreateContext(win) : NULL;
    if (!ctx) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    printf("GPU: %s; OpenGL: %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    int failures = 0;
    for (int i = 1; i < argc; i++) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) { perror(argv[i]); failures++; continue; }
        if (fseek(f, 0, SEEK_END) != 0) { fclose(f); failures++; continue; }
        long size = ftell(f);
        if (size < 0) { fclose(f); failures++; continue; }
        rewind(f);
        char *src = calloc((size_t)size + 1, 1);
        if (!src || fread(src, 1, (size_t)size, f) != (size_t)size) { fclose(f); free(src); failures++; continue; }
        fclose(f);
        GLenum kind = strstr(argv[i], ".v.glsl") ? GL_VERTEX_SHADER : GL_FRAGMENT_SHADER;
        GLuint shader = glCreateShader(kind);
        const GLchar *parts[] = {"#version 150\n#define REIGN_ENGINE 0\n#define TAPIR_ENGINE 1\n#define SEAL_ENGINE 2\n#define ENGINE 0\n", src};
        glShaderSource(shader, 2, parts, NULL); glCompileShader(shader);
        GLint ok; glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok) { char log[8192]; glGetShaderInfoLog(shader, sizeof(log), NULL, log); fprintf(stderr, "%s: %s\n", argv[i], log); failures++; }
        glDeleteShader(shader); free(src);
    }
    glClearColor(0.25f, 0.5f, 0.75f, 1.0f); glClear(GL_COLOR_BUFFER_BIT);
    unsigned char pixel[4] = {0}; glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    if (abs(pixel[0] - 64) > 2 || abs(pixel[1] - 128) > 2 || abs(pixel[2] - 191) > 2 || glGetError() != GL_NO_ERROR) failures++;
    printf("Shaders: %d; failures: %d; pixel: %d,%d,%d\n", argc - 1, failures, pixel[0], pixel[1], pixel[2]);
    SDL_GL_DeleteContext(ctx); SDL_DestroyWindow(win); SDL_Quit();
    return failures ? 1 : 0;
}
