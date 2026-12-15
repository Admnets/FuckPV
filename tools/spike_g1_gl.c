/* tools/spike_g1_gl.c — SPIKE-G1: зонд OpenGL 2.1/FBO/VAO на текущей машине.
 * Собирается только на Windows (MinGW): gcc -O2 tools/spike_g1_gl.c -lopengl32 -lgdi32 -luser32
 */
#include <windows.h>
#include <GL/gl.h>
#ifndef GL_SHADING_LANGUAGE_VERSION
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#endif
#ifndef GL_MAX_TEXTURE_UNITS
#define GL_MAX_TEXTURE_UNITS 0x84E2
#endif
#include <stdio.h>
#include <string.h>

#ifndef GL_EXT_framebuffer_object
#define GL_EXT_framebuffer_object 1
#endif
#ifndef GL_ARB_vertex_array_object
#define GL_ARB_vertex_array_object 1
#endif

typedef void (APIENTRY *glGetStringi_t)(GLenum, GLuint);

static int has_ext(const char* ext, const char* name) {
    size_t n = strlen(name);
    const char* p = ext;
    while (p && *p) {
        p = strstr(p, name);
        if (!p) return 0;
        if ((p == ext || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0')) return 1;
        p += n;
    }
    return 0;
}

int main(void) {
    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "SpikeG1";
    if (!RegisterClassA(&wc)) { printf("RegisterClass failed\n"); return 2; }
    HWND hwnd = CreateWindowA("SpikeG1", "spike", WS_OVERLAPPEDWINDOW,
                              0, 0, 640, 480, NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) { printf("CreateWindow failed\n"); return 2; }
    HDC hdc = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd;
    memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    int pf = ChoosePixelFormat(hdc, &pfd);
    if (!pf || !SetPixelFormat(hdc, pf, &pfd)) { printf("SetPixelFormat failed\n"); return 2; }
    HGLRC rc = wglCreateContext(hdc);
    if (!rc || !wglMakeCurrent(hdc, rc)) { printf("wgl context failed\n"); return 2; }
    const char* vendor = (const char*)glGetString(GL_VENDOR);
    const char* renderer = (const char*)glGetString(GL_RENDERER);
    const char* version = (const char*)glGetString(GL_VERSION);
    const char* glsl = (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION);
    const char* ext = (const char*)glGetString(GL_EXTENSIONS);
    GLint max_tex = 0, max_units = 0, max_attribs = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_tex);
    glGetIntegerv(GL_MAX_TEXTURE_UNITS, &max_units);
    printf("GL_VENDOR=%s\n", vendor ? vendor : "(null)");
    printf("GL_RENDERER=%s\n", renderer ? renderer : "(null)");
    printf("GL_VERSION=%s\n", version ? version : "(null)");
    printf("GLSL=%s\n", glsl ? glsl : "(null)");
    printf("MAX_TEXTURE_SIZE=%d\n", (int)max_tex);
    printf("MAX_TEXTURE_UNITS=%d\n", (int)max_units);
    printf("EXT_framebuffer_object=%d\n", has_ext(ext, "GL_EXT_framebuffer_object"));
    printf("ARB_vertex_array_object=%d\n", has_ext(ext, "GL_ARB_vertex_array_object"));
    printf("EXT_texture_compression_s3tc=%d\n", has_ext(ext, "GL_EXT_texture_compression_s3tc"));
    printf("GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS check skipped (GL2.1)\n");
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(rc);
    ReleaseDC(hwnd, hdc);
    DestroyWindow(hwnd);
    return 0;
}
