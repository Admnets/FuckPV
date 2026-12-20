/* rr_gl_loader.c — fill rr_gl_api for the active GL 2.1 context (T-032). */
#include "rr_gl_loader.h"
#include "rr_internal.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Private hook implemented by mt_platform (src/platform/mt_platform.c). */
void* mt__platform_gl_proc(const char* name);
const char* mt__platform_gl_error(void);

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(sizeof(void*) == sizeof(void (*)(void)),
               "rr_gl_loader: function pointer size differs from void*");
#endif

static void parse_gl_version(const char* s, int* major, int* minor) {
    int m = 0;
    int n = 0;
    *major = 0;
    *minor = 0;
    if (!s) return;
    while (*s != '\0' && (*s < '0' || *s > '9')) s++;
    while (*s >= '0' && *s <= '9') {
        m = m * 10 + (int)(*s - '0');
        s++;
    }
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            n = n * 10 + (int)(*s - '0');
            s++;
        }
    }
    *major = m;
    *minor = n;
}

int rr_gl_api_version(const rr_gl_api* gl, int* out_major, int* out_minor) {
    const char* s;
    int major = 0;
    int minor = 0;
    if (out_major) *out_major = 0;
    if (out_minor) *out_minor = 0;
    if (!gl || !gl->get_string) return 0;
    s = gl->get_string(RR_GL_VERSION);
    if (!s) return 0;
    parse_gl_version(s, &major, &minor);
    if (major == 0 && minor == 0) return 0;
    if (out_major) *out_major = major;
    if (out_minor) *out_minor = minor;
    return 1;
}

rr_status rr_gl_api_load(rr_gl_api* out) {
    rr_gl_api api;
    const char* missing = NULL;
    const char* ver;
    int major = 0;
    int minor = 0;

    if (!out) {
        rr__set_error("rr_gl_api_load: NULL output table");
        return RR_ERR_INVALID;
    }
    memset(&api, 0, sizeof(api));
    api.struct_size = (uint32_t)sizeof(rr_gl_api);

#define RR_LOAD_FIELD(field, name)                                             \
    do {                                                                       \
        void* _fp = mt__platform_gl_proc(name);                                \
        if (!_fp) {                                                            \
            missing = name;                                                    \
            goto fail;                                                         \
        }                                                                      \
        memset(&api.field, 0, sizeof(api.field));                              \
        memcpy(&api.field, &_fp,                                                \
               sizeof(api.field) < sizeof(_fp) ? sizeof(api.field)             \
                                               : sizeof(_fp));                 \
    } while (0)

    /* Shader runtime (T-023). */
    RR_LOAD_FIELD(create_shader, "glCreateShader");
    RR_LOAD_FIELD(shader_source, "glShaderSource");
    RR_LOAD_FIELD(compile_shader, "glCompileShader");
    RR_LOAD_FIELD(get_shader_iv, "glGetShaderiv");
    RR_LOAD_FIELD(get_shader_info_log, "glGetShaderInfoLog");
    RR_LOAD_FIELD(delete_shader, "glDeleteShader");
    RR_LOAD_FIELD(create_program, "glCreateProgram");
    RR_LOAD_FIELD(attach_shader, "glAttachShader");
    RR_LOAD_FIELD(bind_attrib_location, "glBindAttribLocation");
    RR_LOAD_FIELD(link_program, "glLinkProgram");
    RR_LOAD_FIELD(get_program_iv, "glGetProgramiv");
    RR_LOAD_FIELD(get_program_info_log, "glGetProgramInfoLog");
    RR_LOAD_FIELD(use_program, "glUseProgram");
    RR_LOAD_FIELD(delete_program, "glDeleteProgram");
    RR_LOAD_FIELD(get_uniform_location, "glGetUniformLocation");
    /* State (T-024). */
    RR_LOAD_FIELD(enable, "glEnable");
    RR_LOAD_FIELD(disable, "glDisable");
    RR_LOAD_FIELD(viewport, "glViewport");
    RR_LOAD_FIELD(clear_color, "glClearColor");
    RR_LOAD_FIELD(clear_depth, "glClearDepth");
    RR_LOAD_FIELD(clear, "glClear");
    RR_LOAD_FIELD(depth_func, "glDepthFunc");
    RR_LOAD_FIELD(depth_mask, "glDepthMask");
    RR_LOAD_FIELD(cull_face, "glCullFace");
    RR_LOAD_FIELD(front_face, "glFrontFace");
    RR_LOAD_FIELD(blend_func, "glBlendFunc");
    RR_LOAD_FIELD(color_mask, "glColorMask");
    RR_LOAD_FIELD(pixel_storei, "glPixelStorei");
    RR_LOAD_FIELD(read_pixels, "glReadPixels");
    RR_LOAD_FIELD(get_error, "glGetError");
    /* Textures / FBO (T-024). */
    RR_LOAD_FIELD(gen_textures, "glGenTextures");
    RR_LOAD_FIELD(bind_texture, "glBindTexture");
    RR_LOAD_FIELD(tex_image2d, "glTexImage2D");
    RR_LOAD_FIELD(tex_parameteri, "glTexParameteri");
    RR_LOAD_FIELD(delete_textures, "glDeleteTextures");
    RR_LOAD_FIELD(gen_framebuffers, "glGenFramebuffers");
    RR_LOAD_FIELD(bind_framebuffer, "glBindFramebuffer");
    RR_LOAD_FIELD(framebuffer_texture2d, "glFramebufferTexture2D");
    RR_LOAD_FIELD(check_framebuffer_status, "glCheckFramebufferStatus");
    RR_LOAD_FIELD(delete_framebuffers, "glDeleteFramebuffers");
    /* Buffers (T-024). */
    RR_LOAD_FIELD(gen_buffers, "glGenBuffers");
    RR_LOAD_FIELD(bind_buffer, "glBindBuffer");
    RR_LOAD_FIELD(buffer_data, "glBufferData");
    RR_LOAD_FIELD(delete_buffers, "glDeleteBuffers");
    /* Queries (T-024). */
    RR_LOAD_FIELD(get_string, "glGetString");
    RR_LOAD_FIELD(get_integer, "glGetIntegerv");
    /* Compressed textures (T-028). */
    RR_LOAD_FIELD(compressed_tex_image2d, "glCompressedTexImage2D");
    /* Frame draw path (T-031). */
    RR_LOAD_FIELD(vertex_attrib_pointer, "glVertexAttribPointer");
    RR_LOAD_FIELD(enable_vertex_attrib_array, "glEnableVertexAttribArray");
    RR_LOAD_FIELD(disable_vertex_attrib_array,
                  "glDisableVertexAttribArray");
    RR_LOAD_FIELD(draw_elements, "glDrawElements");
    RR_LOAD_FIELD(draw_arrays, "glDrawArrays");
    RR_LOAD_FIELD(active_texture, "glActiveTexture");
    RR_LOAD_FIELD(uniform1i, "glUniform1i");
    RR_LOAD_FIELD(uniform1f, "glUniform1f");
    RR_LOAD_FIELD(uniform2f, "glUniform2f");
    RR_LOAD_FIELD(uniform3f, "glUniform3f");
    RR_LOAD_FIELD(uniform4f, "glUniform4f");
    RR_LOAD_FIELD(uniform1fv, "glUniform1fv");
    RR_LOAD_FIELD(uniform2fv, "glUniform2fv");
    RR_LOAD_FIELD(uniform3fv, "glUniform3fv");
    RR_LOAD_FIELD(uniform4fv, "glUniform4fv");
    RR_LOAD_FIELD(uniform_matrix3fv, "glUniformMatrix3fv");
    RR_LOAD_FIELD(uniform_matrix4fv, "glUniformMatrix4fv");
#undef RR_LOAD_FIELD
    /* T-118: optional glBlitFramebuffer (GL 3.0) or EXT_framebuffer_blit. */
    {
        void* fp = mt__platform_gl_proc("glBlitFramebuffer");
        if (!fp) fp = mt__platform_gl_proc("glBlitFramebufferEXT");
        if (fp) {
            memset(&api.blit_framebuffer, 0, sizeof(api.blit_framebuffer));
            memcpy(&api.blit_framebuffer, &fp,
                   sizeof(api.blit_framebuffer) < sizeof(fp)
                       ? sizeof(api.blit_framebuffer)
                       : sizeof(fp));
        }
    }

    ver = api.get_string(RR_GL_VERSION);
    if (!ver) {
        rr__set_error("rr_gl_api_load: glGetString(GL_VERSION) returned NULL");
        return RR_ERR_UNSUPPORTED;
    }
    parse_gl_version(ver, &major, &minor);
    if (major < 2 || (major == 2 && minor < 1)) {
        rr__set_error("rr_gl_api_load: OpenGL %d.%d is below required 2.1",
                      major, minor);
        return RR_ERR_UNSUPPORTED;
    }
    *out = api;
    rr__clear_error();
    return RR_OK;

fail:
    {
        const char* perr = mt__platform_gl_error();
        if (perr && perr[0] != '\0') {
            rr__set_error("rr_gl_api_load: missing GL function %s (%s)",
                          missing ? missing : "?", perr);
        } else {
            rr__set_error("rr_gl_api_load: missing GL function %s",
                          missing ? missing : "?");
        }
    }
    memset(out, 0, sizeof(*out));
    return RR_ERR_UNSUPPORTED;
}
