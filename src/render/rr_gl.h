/* rr_gl.h — private minimal OpenGL 2.1 API table for render_retro
 * (T-023/T-024/T-028/T-031).
 *
 * No GL headers or GL libraries are included: the runtime only calls the
 * function pointers supplied in rr_gl_api by the future GL core (glad/WebGL
 * glue) or by the mock table in tests. Types/constants use the rr_gl_ prefix
 * to avoid colliding with real GL headers in the translation unit that builds
 * the table.
 *
 * T-024 extends the original shader-only table (15 pointers, first fields kept
 * unchanged for rr_shader.c) with the minimal state/texture/FBO/buffer/query
 * subset needed by the GL core slice 1. T-028 appends compressed texture upload
 * (compressed_tex_image2d) for DXT/ETC1/ASTC resources; earlier fields keep
 * their positions. T-031 appends the draw/uniform/attribute calls needed by
 * rr_render_frame (all appended after compressed_tex_image2d; earlier fields
 * keep their positions). rr_shader_init checks its 15 shader pointers only;
 * rr__core_bind_gl validates the full table and struct_size.
 */
#ifndef RR_GL_H
#define RR_GL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned int  rr_gl_enum;
typedef unsigned int  rr_gl_uint;
typedef int           rr_gl_int;
typedef int           rr_gl_sizei;
typedef ptrdiff_t     rr_gl_sizeiptr;
typedef unsigned int  rr_gl_bitfield;
typedef char          rr_gl_char;
typedef unsigned char rr_gl_boolean;
typedef float         rr_gl_float;

/* Shader objects/parameters (T-023). */
#define RR_GL_VERTEX_SHADER      0x8B31u
#define RR_GL_FRAGMENT_SHADER    0x8B30u
#define RR_GL_COMPILE_STATUS     0x8B81u
#define RR_GL_LINK_STATUS        0x8B82u
#define RR_GL_INFO_LOG_LENGTH    0x8B84u
#define RR_GL_TRUE               1
#define RR_GL_FALSE              0
#define RR_GL_NO_PROGRAM         0u

/* State / clear. */
#define RR_GL_COLOR_BUFFER_BIT   0x00004000u
#define RR_GL_DEPTH_BUFFER_BIT   0x00000100u
#define RR_GL_DEPTH_TEST         0x0B71u
#define RR_GL_CULL_FACE          0x0B44u
#define RR_GL_BLEND              0x0BE2u
#define RR_GL_LEQUAL             0x0203u
#define RR_GL_CCW                0x0901u
#define RR_GL_BACK               0x0405u
#define RR_GL_SRC_ALPHA          0x0302u
#define RR_GL_ONE_MINUS_SRC_ALPHA 0x0303u
#define RR_GL_ONE                0x0001u

/* Draw primitives / vertex attribute types / texture units (T-031/T-070). */
#define RR_GL_LINES              0x0001u
#define RR_GL_TRIANGLES          0x0004u
#define RR_GL_FLOAT              0x1406u
#define RR_GL_BYTE               0x1400u
#define RR_GL_TEXTURE0           0x84C0u

/* Textures / framebuffer objects. */
#define RR_GL_TEXTURE_2D              0x0DE1u
#define RR_GL_FRAMEBUFFER             0x8D40u
#define RR_GL_READ_FRAMEBUFFER        0x8CA8u
#define RR_GL_DRAW_FRAMEBUFFER        0x8CA9u
#define RR_GL_COLOR_ATTACHMENT0       0x8CE0u
#define RR_GL_DEPTH_ATTACHMENT        0x8D00u
#define RR_GL_RGBA8                   0x8058u
#define RR_GL_RGBA                    0x1908u
#define RR_GL_DEPTH_COMPONENT16       0x81A5u
#define RR_GL_DEPTH_COMPONENT         0x1902u
#define RR_GL_UNSIGNED_BYTE           0x1401u
#define RR_GL_UNSIGNED_SHORT          0x1403u
#define RR_GL_UNSIGNED_INT            0x1405u
#define RR_GL_FRAMEBUFFER_COMPLETE    0x8CD5u
#define RR_GL_LINEAR                  0x2601u
#define RR_GL_NEAREST                 0x2600u
#define RR_GL_CLAMP_TO_EDGE           0x812Fu
#define RR_GL_TEXTURE_MIN_FILTER      0x2801u
#define RR_GL_TEXTURE_MAG_FILTER      0x2800u
#define RR_GL_TEXTURE_WRAP_S          0x2802u
#define RR_GL_TEXTURE_WRAP_T          0x2803u
#define RR_GL_UNPACK_ALIGNMENT        0x0CF5u
#define RR_GL_PACK_ALIGNMENT          0x0D05u

/* Texture upload formats / filters / wraps (T-028, GL 2.1 + WebGL1). */
#define RR_GL_ALPHA                     0x1906u
#define RR_GL_LUMINANCE                 0x1909u
#define RR_GL_RGB                       0x1907u
#define RR_GL_RGB565                    0x8D62u
#define RR_GL_RGBA4                     0x8056u
#define RR_GL_UNSIGNED_SHORT_5_6_5      0x8363u
#define RR_GL_UNSIGNED_SHORT_4_4_4_4    0x8033u
#define RR_GL_REPEAT                    0x2901u
#define RR_GL_MIRRORED_REPEAT           0x8370u
#define RR_GL_NEAREST_MIPMAP_NEAREST    0x2700u
#define RR_GL_LINEAR_MIPMAP_LINEAR      0x2703u

/* Compressed texture formats (DXT/ETC1/ASTC). */
#define RR_GL_COMPRESSED_RGB_S3TC_DXT1_EXT       0x83F0u
#define RR_GL_COMPRESSED_RGBA_S3TC_DXT1_EXT      0x83F1u
#define RR_GL_COMPRESSED_RGBA_S3TC_DXT5_EXT      0x83F3u
#define RR_GL_ETC1_RGB8_OES                      0x8D64u
#define RR_GL_COMPRESSED_RGBA_ASTC_4x4_KHR       0x93B0u

/* Buffers (GL 2.1 VBO/IBO). */
#define RR_GL_ARRAY_BUFFER         0x8892u
#define RR_GL_ELEMENT_ARRAY_BUFFER 0x8893u
#define RR_GL_STATIC_DRAW          0x88E4u
#define RR_GL_DYNAMIC_DRAW         0x88E8u

/* Queries / strings. */
#define RR_GL_VENDOR                            0x1F00u
#define RR_GL_RENDERER                          0x1F01u
#define RR_GL_VERSION                           0x1F02u
#define RR_GL_EXTENSIONS                        0x1F03u
#define RR_GL_SHADING_LANGUAGE_VERSION          0x8B8Cu
#define RR_GL_MAX_TEXTURE_SIZE                  0x0D33u
#define RR_GL_MAX_TEXTURE_IMAGE_UNITS           0x8872u
#define RR_GL_MAX_VERTEX_ATTRIBS                0x8869u
#define RR_GL_MAX_VARYING_FLOATS                0x8B4Bu
#define RR_GL_MAX_VERTEX_UNIFORM_COMPONENTS     0x8B4Au
#define RR_GL_MAX_FRAGMENT_UNIFORM_COMPONENTS   0x8B49u
#define RR_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT    0x84FFu

/* Function-pointer table covering the GL 2.1 shader + core slice-1 minimum.
 * The first 15 shader pointers are unchanged from T-023. All core pointers
 * are validated by rr__core_bind_gl before rr_init uses them.
 */
typedef struct rr_gl_api {
    uint32_t struct_size; /* must be sizeof(rr_gl_api) */
    /* --- shader runtime (T-023, unchanged order) --- */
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
    /* --- state (T-024) --- */
    void (*enable)(rr_gl_enum cap);
    void (*disable)(rr_gl_enum cap);
    void (*viewport)(rr_gl_int x, rr_gl_int y, rr_gl_int w, rr_gl_int h);
    void (*clear_color)(rr_gl_float r, rr_gl_float g, rr_gl_float b,
                        rr_gl_float a);
    /* float parameter: desktop binders cast to GLdouble; WebGL takes float. */
    void (*clear_depth)(rr_gl_float depth);
    void (*clear)(rr_gl_bitfield mask);
    void (*depth_func)(rr_gl_enum func);
    void (*depth_mask)(rr_gl_boolean flag);
    void (*cull_face)(rr_gl_enum mode);
    void (*front_face)(rr_gl_enum mode);
    void (*blend_func)(rr_gl_enum sfactor, rr_gl_enum dfactor);
    void (*color_mask)(rr_gl_boolean r, rr_gl_boolean g, rr_gl_boolean b,
                       rr_gl_boolean a);
    void (*pixel_storei)(rr_gl_enum pname, rr_gl_int param);
    void (*read_pixels)(rr_gl_int x, rr_gl_int y, rr_gl_int w, rr_gl_int h,
                        rr_gl_enum format, rr_gl_enum type, void* pixels);
    rr_gl_enum (*get_error)(void);
    /* --- textures / FBO (T-024) --- */
    void (*gen_textures)(rr_gl_sizei n, rr_gl_uint* textures);
    void (*bind_texture)(rr_gl_enum target, rr_gl_uint texture);
    void (*tex_image2d)(rr_gl_enum target, rr_gl_int level,
                        rr_gl_int internalformat, rr_gl_sizei width,
                        rr_gl_sizei height, rr_gl_int border,
                        rr_gl_enum format, rr_gl_enum type,
                        const void* pixels);
    void (*tex_parameteri)(rr_gl_enum target, rr_gl_enum pname,
                           rr_gl_int param);
    void (*delete_textures)(rr_gl_sizei n, const rr_gl_uint* textures);
    void (*gen_framebuffers)(rr_gl_sizei n, rr_gl_uint* framebuffers);
    void (*bind_framebuffer)(rr_gl_enum target, rr_gl_uint framebuffer);
    void (*framebuffer_texture2d)(rr_gl_enum target, rr_gl_enum attachment,
                                  rr_gl_enum textarget, rr_gl_uint texture,
                                  rr_gl_int level);
    rr_gl_enum (*check_framebuffer_status)(rr_gl_enum target);
    void (*delete_framebuffers)(rr_gl_sizei n,
                                const rr_gl_uint* framebuffers);
    /* --- buffers (T-024) --- */
    void (*gen_buffers)(rr_gl_sizei n, rr_gl_uint* buffers);
    void (*bind_buffer)(rr_gl_enum target, rr_gl_uint buffer);
    void (*buffer_data)(rr_gl_enum target, rr_gl_sizeiptr size,
                        const void* data, rr_gl_enum usage);
    void (*delete_buffers)(rr_gl_sizei n, const rr_gl_uint* buffers);
    /* --- queries (T-024) --- */
    const rr_gl_char* (*get_string)(rr_gl_enum name);
    void (*get_integer)(rr_gl_enum pname, rr_gl_int* data);
    /* --- compressed texture upload (T-028, appended after T-024 fields) --- */
    void (*compressed_tex_image2d)(rr_gl_enum target, rr_gl_int level,
                                   rr_gl_enum internalformat,
                                   rr_gl_sizei width, rr_gl_sizei height,
                                   rr_gl_int border, rr_gl_sizei image_size,
                                   const void* data);
    /* --- frame draw path (T-031, appended after T-028 fields) --- */
    void (*vertex_attrib_pointer)(rr_gl_uint index, rr_gl_int size,
                                  rr_gl_enum type, rr_gl_boolean normalized,
                                  rr_gl_sizei stride, const void* pointer);
    void (*enable_vertex_attrib_array)(rr_gl_uint index);
    void (*disable_vertex_attrib_array)(rr_gl_uint index);
    void (*draw_elements)(rr_gl_enum mode, rr_gl_sizei count,
                          rr_gl_enum type, const void* indices);
    void (*draw_arrays)(rr_gl_enum mode, rr_gl_int first, rr_gl_sizei count);
    void (*active_texture)(rr_gl_enum texture);
    void (*uniform1i)(rr_gl_int location, rr_gl_int v0);
    void (*uniform1f)(rr_gl_int location, rr_gl_float v0);
    void (*uniform2f)(rr_gl_int location, rr_gl_float v0, rr_gl_float v1);
    void (*uniform3f)(rr_gl_int location, rr_gl_float v0, rr_gl_float v1,
                      rr_gl_float v2);
    void (*uniform4f)(rr_gl_int location, rr_gl_float v0, rr_gl_float v1,
                      rr_gl_float v2, rr_gl_float v3);
    void (*uniform1fv)(rr_gl_int location, rr_gl_sizei count,
                       const rr_gl_float* value);
    void (*uniform2fv)(rr_gl_int location, rr_gl_sizei count,
                       const rr_gl_float* value);
    void (*uniform3fv)(rr_gl_int location, rr_gl_sizei count,
                       const rr_gl_float* value);
    void (*uniform4fv)(rr_gl_int location, rr_gl_sizei count,
                       const rr_gl_float* value);
    void (*uniform_matrix3fv)(rr_gl_int location, rr_gl_sizei count,
                              rr_gl_boolean transpose,
                              const rr_gl_float* value);
    void (*uniform_matrix4fv)(rr_gl_int location, rr_gl_sizei count,
                              rr_gl_boolean transpose,
                              const rr_gl_float* value);
    /* --- T-118 optional framebuffer blit (appended; may be NULL) --------
     * GL 3.0 glBlitFramebuffer or EXT_framebuffer_blit glBlitFramebufferEXT.
     * Optional: mock tables and GL 2.1 contexts without the extension leave
     * it NULL and the renderer keeps the shader final pass. */
    void (*blit_framebuffer)(rr_gl_int src_x0, rr_gl_int src_y0,
                             rr_gl_int src_x1, rr_gl_int src_y1,
                             rr_gl_int dst_x0, rr_gl_int dst_y0,
                             rr_gl_int dst_x1, rr_gl_int dst_y1,
                             rr_gl_bitfield mask, rr_gl_enum filter);
} rr_gl_api;

#ifdef __cplusplus
}
#endif
#endif /* RR_GL_H */
