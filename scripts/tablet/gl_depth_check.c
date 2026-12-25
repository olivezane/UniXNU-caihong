// Two layers whose depths are one step apart must not tie. Firefox draws a page front to back with a depth number for each box; when neighbours tie,
// the lower one covers the upper one. For each number of steps: pairs drawn upper layer first, how many pixels show the lower one, and how far the depths
// are from the right ones. "-v" prints every line, not only the wrong ones. Tests another driver with gl_driver.m.
// clang -DGL_SILENCE_DEPRECATION gl_depth_check.c -framework OpenGL -o gl_depth_check
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
static GLuint shader(GLenum kind, const char *text) {
    GLuint s = glCreateShader(kind); glShaderSource(s, 1, &text, 0); glCompileShader(s);
    GLint ok; glGetShaderiv(s, GL_COMPILE_STATUS, &ok); if (!ok) { char l[999]; glGetShaderInfoLog(s, 999, 0, l); puts(l); exit(2); } return s;
}
int main(int argc, char **argv) {
    CGLPixelFormatAttribute a[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core, kCGLPFAAccelerated, 0 };
    CGLPixelFormatObj f; GLint n; CGLContextObj c;
    if (CGLChoosePixelFormat(a, &f, &n) || !f || CGLCreateContext(f, 0, &c)) { puts("no accelerated OpenGL"); return 2; }
    CGLSetCurrentContext(c); printf("%s\n", glGetString(GL_RENDERER));
    const GLenum formats[] = { GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT32F, GL_DEPTH24_STENCIL8 }; const char *names[] = { "D24", "D32F", "D24S8" };
    GLuint vao; glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    GLuint p = glCreateProgram();
    glAttachShader(p, shader(GL_VERTEX_SHADER, "#version 150\nuniform mat4 m; uniform int first; uniform vec2 cells; out vec4 colour; flat out int unused;\n"
        "void main() { int cell = gl_InstanceID / 2; int upper = 1 - gl_InstanceID % 2; vec2 q = vec2(gl_VertexID & 1, gl_VertexID >> 1);\n"
        "vec2 at = vec2(mod(float(cell), cells.x), floor(float(cell) / cells.x)); float z = float(first + cell * 2 + upper);\n"
        "gl_Position = m * vec4((at + q) * 4.0, z, 1.0); colour = upper == 1 ? vec4(0, 1, 0, 1) : vec4(1, 0, 0, 1); unused = cell; }"));
    glAttachShader(p, shader(GL_FRAGMENT_SHADER, "#version 150\nin vec4 colour; out vec4 o; void main() { o = colour; }"));
    glLinkProgram(p); glUseProgram(p);
    enum { W = 256, H = 256 }; static unsigned char px[W * H * 4]; static float depth[W * H]; int bad = 0, lines = 0;
    for (int i = 0; i < 3; i++) {
        GLuint fb, rb[2]; glGenFramebuffers(1, &fb); glBindFramebuffer(GL_FRAMEBUFFER, fb); glGenRenderbuffers(2, rb);
        glBindRenderbuffer(GL_RENDERBUFFER, rb[0]); glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, W, H); glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rb[0]);
        glBindRenderbuffer(GL_RENDERBUFFER, rb[1]); glRenderbufferStorage(GL_RENDERBUFFER, formats[i], W, H);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, i == 2 ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, rb[1]);
        GLint bits = 0; glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE, &bits);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { printf("%s incomplete\n", names[i]); continue; }
        glViewport(0, 0, W, H); glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
        for (int log = 16; log <= 24; log += 2) for (int where = 0; where < 3; where++) {
            const int steps = 1 << log, first = where == 0 ? 0 : where == 1 ? steps / 2 : steps - 8194;
            if (first < 0) continue;
            // As WebRender: numbers from 0 (far) to steps (near).
            const float m[16] = { 2.f / W, 0, 0, 0,  0, 2.f / H, 0, 0,  0, 0, -2.f / steps, 0,  -1, -1, 1, 1 };
            glUniformMatrix4fv(glGetUniformLocation(p, "m"), 1, 0, m); glUniform1i(glGetUniformLocation(p, "first"), first); glUniform2f(glGetUniformLocation(p, "cells"), W / 4, H / 4);
            glClearColor(0, 0, 1, 1); glClearDepth(1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, W * H / 16 * 2);
            glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, px); glReadPixels(0, 0, W, H, GL_DEPTH_COMPONENT, GL_FLOAT, depth);
            int red = 0, none = 0; for (int k = 0; k < W * H; k++) { red += px[k * 4] > 128; none += px[k * 4 + 2] > 128; }
            double worst = 0;
            for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
                const double want = first + (y / 4 * (W / 4) + x / 4) * 2 + 1, got = steps - (double)depth[y * W + x] * steps;
                if (fabs(got - want) > worst) worst = fabs(got - want);
            }
            const int wrong = red || none || worst > 0.5; bad += wrong; lines++;
            if (wrong || (argc > 1 && !strcmp(argv[1], "-v")))
                printf("%s %s(%d) 2^%d steps from %d: lower layer on top in %d of %d, nothing drawn %d, depth off by up to %.2f steps\n", wrong ? "BAD" : "ok ",
                       names[i], bits, log, first, red, W * H, none, worst);
        }
        // Clearing a part is a draw of its own in the GL renderer.
        glEnable(GL_SCISSOR_TEST);
        for (int k = 0; k <= 4; k++) {
            const float value = k * .25f; glScissor(16, 16, 32, 32); glClearDepth(value); glClear(GL_DEPTH_BUFFER_BIT);
            glReadPixels(20, 20, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, depth); lines++;
            if (fabsf(depth[0] - value) > 1e-6f) { bad++; printf("BAD %s clear of a part to %.2f gave %.4f\n", names[i], value, depth[0]); }
        }
        glDisable(GL_SCISSOR_TEST);
    }
    printf("%d of %d checks wrong\n", bad, lines);
    return bad != 0;
}
