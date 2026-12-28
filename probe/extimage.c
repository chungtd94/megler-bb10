/*
 * What BlackBerry 10's OpenGL ES 2.0 driver makes an external texture (GL_TEXTURE_EXTERNAL_OES) of: an EGL image of a 2D texture, as an app that draws its films itself is
 * given their frames elsewhere, and one of a Screen pixmap in several formats; each drawn through samplerExternalOES into a texture and read back.
 */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <dlfcn.h>
#include <screen/screen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GL_TEXTURE_EXTERNAL_OES
#define GL_TEXTURE_EXTERNAL_OES 0x8D65
#endif
static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC target_texture;
static EGLDisplay dpy;
static EGLContext ctx;
static GLuint prog, out_tex, fbo;

static void *found(const char *name)
{
    void *p = (void *)eglGetProcAddress(name);
    return p ? p : dlsym(RTLD_DEFAULT, name);
}

static GLuint shader(GLenum kind, const char *text)
{
    GLuint s = glCreateShader(kind);
    GLint ok = 0;
    char log[500] = "";
    glShaderSource(s, 1, &text, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) glGetShaderInfoLog(s, sizeof(log), NULL, log), printf("shader: %s\n", log);
    return s;
}

static void said(const char *what)
{
    GLenum e = glGetError();
    printf("  %-44s gl 0x%x egl 0x%x\n", what, (unsigned)e, (unsigned)eglGetError());
}

static void drawn(GLuint tex)
{
    static const float quad[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
    unsigned char px[4] = { 0 };
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, 16, 16);
    glClearColor(1, 0, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glUseProgram(prog);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, quad);
    glEnableVertexAttribArray(0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    said("drawn through samplerExternalOES");
    glReadPixels(8, 8, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
    printf("  read back %d %d %d %d\n", px[0], px[1], px[2], px[3]);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

static void of_texture(int w, int h, GLenum min, int order)
{
    static const EGLint none[] = { EGL_NONE }, kept[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
    unsigned char *px = malloc((size_t)w * h * 4);
    GLuint t, ext;
    EGLImageKHR im;
    int i;
    for (i = 0; i < w * h; i++) px[i * 4] = 10, px[i * 4 + 1] = 200, px[i * 4 + 2] = 60, px[i * 4 + 3] = 255;
    printf("a 2D texture of %dx%d, filter 0x%x, way %d\n", w, h, (unsigned)min, order);
    glGenTextures(1, &ext);
    if (order & 2) glBindTexture(GL_TEXTURE_EXTERNAL_OES, ext);
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)min);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    said("the texture made");
    if (order & 1) glFinish();
    im = create_image(dpy, ctx, EGL_GL_TEXTURE_2D_KHR, (EGLClientBuffer)(size_t)t, order & 4 ? kept : none);
    printf("  image %p\n", (void *)im);
    said("eglCreateImageKHR");
    if (im) {
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, ext);
        said("bound as external");
        target_texture(GL_TEXTURE_EXTERNAL_OES, im);
        said("glEGLImageTargetTexture2DOES");
        drawn(ext);
        destroy_image(dpy, im);
    }
    glDeleteTextures(1, &t);
    glDeleteTextures(1, &ext);
    free(px);
}

/* One external texture shown pictures of one size after another, as the core's external_upload has it: the texture and the image of the size before let go of first. */
static void of_sizes(void)
{
    static const EGLint none[] = { EGL_NONE };
    static const int sizes[][2] = { { 168, 94 }, { 8, 8 }, { 168, 94 }, { 16, 16 }, { 32, 32 }, { 33, 5 }, { 64, 64 }, { 4, 4 }, { 1, 1 }, { 640, 360 } };
    unsigned char *px = malloc(640 * 360 * 4);
    GLuint t = 0, ext;
    EGLImageKHR im = EGL_NO_IMAGE_KHR;
    unsigned k;
    int i;
    glGenTextures(1, &ext);
    for (k = 0; k < sizeof(sizes) / sizeof(sizes[0]); k++) {
        const int w = sizes[k][0], h = sizes[k][1];
        for (i = 0; i < w * h; i++) px[i * 4] = (unsigned char)(10 + k), px[i * 4 + 1] = 200, px[i * 4 + 2] = 60, px[i * 4 + 3] = 255;
        printf("one external texture, its picture %u of %dx%d\n", k, w, h);
        if (im) destroy_image(dpy, im);
        if (t) glDeleteTextures(1, &t);
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        im = create_image(dpy, ctx, EGL_GL_TEXTURE_2D_KHR, (EGLClientBuffer)(size_t)t, none);
        printf("  image %p\n", (void *)im);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, ext);
        target_texture(GL_TEXTURE_EXTERNAL_OES, im);
        said("glEGLImageTargetTexture2DOES");
        drawn(ext);
    }
    if (im) destroy_image(dpy, im);
    glDeleteTextures(1, &t);
    glDeleteTextures(1, &ext);
    free(px);
}

static void of_pixmap(screen_context_t sc, int w, int h, int format, const char *name, int usage)
{
    screen_pixmap_t p = NULL;
    screen_buffer_t b = NULL;
    int size[2] = { w, h }, stride = 0, i, x;
    void *at = NULL;
    GLuint ext;
    EGLImageKHR im;
    static const EGLint none[] = { EGL_NONE };
    printf("a pixmap of %dx%d, %s, usage 0x%x\n", w, h, name, usage);
    if (screen_create_pixmap(&p, sc)) { printf("  not made\n"); return; }
    screen_set_pixmap_property_iv(p, SCREEN_PROPERTY_FORMAT, &format);
    screen_set_pixmap_property_iv(p, SCREEN_PROPERTY_USAGE, &usage);
    screen_set_pixmap_property_iv(p, SCREEN_PROPERTY_BUFFER_SIZE, size);
    if (screen_create_pixmap_buffer(p)) { printf("  no buffer\n"); screen_destroy_pixmap(p); return; }
    screen_get_pixmap_property_pv(p, SCREEN_PROPERTY_RENDER_BUFFERS, (void **)&b);
    screen_get_buffer_property_pv(b, SCREEN_PROPERTY_POINTER, &at);
    screen_get_buffer_property_iv(b, SCREEN_PROPERTY_STRIDE, &stride);
    printf("  at %p, rows of %d\n", at, stride);
    if (at)
        for (i = 0; i < h; i++)
            for (x = 0; x < w * 4; x += 4) {
                unsigned char *o = (unsigned char *)at + i * stride + x;
                o[0] = 60, o[1] = 200, o[2] = 10, o[3] = 255;   /* B G R A in memory */
            }
    screen_flush_blits(sc, SCREEN_WAIT_IDLE);
    im = create_image(dpy, EGL_NO_CONTEXT, EGL_NATIVE_PIXMAP_KHR, (EGLClientBuffer)p, none);
    printf("  image %p\n", (void *)im);
    said("eglCreateImageKHR");
    if (im) {
        glGenTextures(1, &ext);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, ext);
        target_texture(GL_TEXTURE_EXTERNAL_OES, im);
        said("glEGLImageTargetTexture2DOES");
        drawn(ext);
        destroy_image(dpy, im);
        glDeleteTextures(1, &ext);
    }
    screen_destroy_pixmap(p);
}

int main(void)
{
    static const EGLint want[] = { EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE };
    static const EGLint two[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE }, small[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
    EGLConfig cfg;
    EGLint n = 0;
    EGLSurface s;
    screen_context_t sc;
    dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    setvbuf(stdout, NULL, _IONBF, 0);
    printf("init %d", (int)eglInitialize(dpy, NULL, NULL));
    printf(" choose %d", (int)eglChooseConfig(dpy, want, &cfg, 1, &n));
    printf(" (%d)", (int)n);
    ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, two);
    printf(" context %p 0x%x", (void *)ctx, (unsigned)eglGetError());
    s = eglCreatePbufferSurface(dpy, cfg, small);
    printf(" surface %p 0x%x", (void *)s, (unsigned)eglGetError());
    printf(" current %d 0x%x\n", (int)eglMakeCurrent(dpy, s, s, ctx), (unsigned)eglGetError());
    setvbuf(stdout, NULL, _IONBF, 0);
    create_image = (PFNEGLCREATEIMAGEKHRPROC)found("eglCreateImageKHR");
    destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)found("eglDestroyImageKHR");
    target_texture = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)found("glEGLImageTargetTexture2DOES");
    printf("create %p, destroy %p, target %p\n", (void *)create_image, (void *)destroy_image, (void *)target_texture);
    if (!create_image || !destroy_image || !target_texture) return 1;
    printf("%s, %s\n%s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION), glGetString(GL_EXTENSIONS));
    prog = glCreateProgram();
    glAttachShader(prog, shader(GL_VERTEX_SHADER, "attribute vec2 p; varying vec2 u; void main() { u = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }"));
    glAttachShader(prog, shader(GL_FRAGMENT_SHADER, "#extension GL_OES_EGL_image_external : require\nprecision mediump float; varying vec2 u; uniform samplerExternalOES t; void main() { gl_FragColor = texture2D(t, u); }"));
    glBindAttribLocation(prog, 0, "p");
    glLinkProgram(prog);
    glGenTextures(1, &out_tex);
    glBindTexture(GL_TEXTURE_2D, out_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out_tex, 0);
    said("ready");
    of_texture(168, 94, GL_LINEAR, 0);
    of_texture(256, 128, GL_LINEAR, 0);
    of_texture(168, 94, GL_NEAREST, 1);
    of_texture(168, 94, GL_LINEAR, 3);
    of_texture(256, 256, GL_LINEAR, 7);
    of_sizes();
    screen_create_context(&sc, 0);
    of_pixmap(sc, 168, 94, SCREEN_FORMAT_RGBA8888, "RGBA8888", SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_NATIVE | SCREEN_USAGE_WRITE);
    of_pixmap(sc, 168, 94, SCREEN_FORMAT_RGBX8888, "RGBX8888", SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_NATIVE | SCREEN_USAGE_WRITE);
    of_pixmap(sc, 720, 1280, SCREEN_FORMAT_RGBA8888, "RGBA8888", SCREEN_USAGE_OPENGL_ES2 | SCREEN_USAGE_NATIVE | SCREEN_USAGE_WRITE);
    return 0;
}
