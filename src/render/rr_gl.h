/* rr_gl.h — private minimal OpenGL 2.1 shader API table for render_retro (T-023).
 *
 * No GL headers or GL libraries are included: the runtime only calls the
 * function pointers supplied in rr_gl_api by the future GL core (glad/WebGL
 * glue) or by the mock table in tests. Types/constants use the rr_gl_ prefix
 * to avoid colliding with real GL headers in the translation unit that builds
 * the table.
 */
#ifndef RR_GL_H
#define RR_GL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned int  rr_gl_enum;
typedef unsigned int  rr_gl_uint;
typedef int           rr_gl_int;
typedef int           rr_gl_sizei;
typedef char          rr_gl_char;
typedef unsigned char rr_gl_boolean;

#define RR_GL_VERTEX_SHADER      0x8B31u
#define RR_GL_FRAGMENT_SHADER    0x8B30u
#define RR_GL_COMPILE_STATUS     0x8B81u
#define RR_GL_LINK_STATUS        0x8B82u
#define RR_GL_INFO_LOG_LENGTH    0x8B84u
#define RR_GL_TRUE               1
#define RR_GL_FALSE              0
#define RR_GL_NO_PROGRAM         0u

/* Function-pointer table covering the GL 2.1 shader minimum. Every pointer
 * must be non-NULL; rr_shader_init validates the table and copies it.
 */
typedef struct rr_gl_api {
    uint32_t struct_size; /* must be sizeof(rr_gl_api) */
    rr_gl_uint (*create_shader)(rr_gl_enum type);
    void (*shader_source)(rr_gl_uint shader, rr_gl_sizei count,
                          const rr_gl_char* const* string,
                          const rr_gl_int* length);
    void (*compile_shader)(rr_gl_uint shader);
    void (*get_shader_iv)(rr_gl_uint shader, rr_gl_enum pname,
                          rr_gl_int* params);
    void (*get_shader_info_log)(rr_gl_uint shader, rr_gl_sizei buf_size,
                                rr_gl_sizei* length, rr_gl_char* info_log);
    void (*delete_shader)(rr_gl_uint shader);
    rr_gl_uint (*create_program)(void);
    void (*attach_shader)(rr_gl_uint program, rr_gl_uint shader);
    void (*bind_attrib_location)(rr_gl_uint program, rr_gl_uint index,
                                 const rr_gl_char* name);
    void (*link_program)(rr_gl_uint program);
    void (*get_program_iv)(rr_gl_uint program, rr_gl_enum pname,
                           rr_gl_int* params);
    void (*get_program_info_log)(rr_gl_uint program, rr_gl_sizei buf_size,
                                 rr_gl_sizei* length, rr_gl_char* info_log);
    void (*use_program)(rr_gl_uint program);
    void (*delete_program)(rr_gl_uint program);
    rr_gl_int (*get_uniform_location)(rr_gl_uint program,
                                      const rr_gl_char* name);
} rr_gl_api;

#ifdef __cplusplus
}
#endif
#endif /* RR_GL_H */
