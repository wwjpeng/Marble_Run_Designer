#include "gl_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

#if defined(MRM_UI_RENDER_REAL_DEPS)
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#endif

namespace mrm::ui_render::detail {
namespace {

#if defined(MRM_UI_RENDER_REAL_DEPS)
struct Mat4 { float v[16]{}; };

Mat4 identity() noexcept
{
    Mat4 r{}; r.v[0] = r.v[5] = r.v[10] = r.v[15] = 1.0F; return r;
}

Mat4 multiply(const Mat4& a, const Mat4& b) noexcept
{
    Mat4 r{};
    for (int c = 0; c < 4; ++c) for (int row = 0; row < 4; ++row)
        r.v[c * 4 + row] = a.v[row] * b.v[c * 4] + a.v[4 + row] * b.v[c * 4 + 1] +
                           a.v[8 + row] * b.v[c * 4 + 2] + a.v[12 + row] * b.v[c * 4 + 3];
    return r;
}

Mat4 perspective(float aspect) noexcept
{
    const float tangent = std::tan(1.0471975512F * 0.5F);
    const float near_plane = 0.05F; const float far_plane = 400.0F;
    Mat4 r{}; aspect = std::max(aspect, 0.1F);
    r.v[0] = 1.0F / (aspect * tangent); r.v[5] = 1.0F / tangent;
    r.v[10] = -(far_plane + near_plane) / (far_plane - near_plane); r.v[11] = -1.0F;
    r.v[14] = -(2.0F * far_plane * near_plane) / (far_plane - near_plane); return r;
}

Mat4 look_at(const Vec3& eye, const Vec3& center) noexcept
{
    const auto sub = [](Vec3 a, Vec3 b) { return Vec3{a.x - b.x, a.y - b.y, a.z - b.z}; };
    const auto dot = [](Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    const auto cross = [](Vec3 a, Vec3 b) { return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    const auto normalize = [](Vec3 a) { const float l = std::sqrt(a.x*a.x + a.y*a.y + a.z*a.z); return l > 1.0e-5F ? Vec3{a.x/l,a.y/l,a.z/l} : Vec3{0.0F,1.0F,0.0F}; };
    const Vec3 f = normalize(sub(center, eye)); const Vec3 s = normalize(cross(f, Vec3{0.0F,1.0F,0.0F})); const Vec3 u = cross(s, f);
    Mat4 r = identity(); r.v[0]=s.x; r.v[1]=u.x; r.v[2]=-f.x; r.v[4]=s.y; r.v[5]=u.y; r.v[6]=-f.y; r.v[8]=s.z; r.v[9]=u.z; r.v[10]=-f.z;
    r.v[12]=-dot(s,eye); r.v[13]=-dot(u,eye); r.v[14]=dot(f,eye); return r;
}

Mat4 model_matrix(Vec3 p, Vec3 scale) noexcept
{
    Mat4 r = identity(); r.v[0]=scale.x; r.v[5]=scale.y; r.v[10]=scale.z; r.v[12]=p.x; r.v[13]=p.y; r.v[14]=p.z; return r;
}

Mat4 model_matrix(Vec3 p, Vec3 scale, Quat q) noexcept
{
    const float n = std::sqrt(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w);
    if (n > 1.0e-6F) { q.x /= n; q.y /= n; q.z /= n; q.w /= n; }
    const float xx=q.x*q.x, yy=q.y*q.y, zz=q.z*q.z;
    const float xy=q.x*q.y, xz=q.x*q.z, yz=q.y*q.z;
    const float wx=q.w*q.x, wy=q.w*q.y, wz=q.w*q.z;
    Mat4 r = identity();
    r.v[0]=(1.0F-2.0F*(yy+zz))*scale.x; r.v[1]=(2.0F*(xy+wz))*scale.x; r.v[2]=(2.0F*(xz-wy))*scale.x;
    r.v[4]=(2.0F*(xy-wz))*scale.y; r.v[5]=(1.0F-2.0F*(xx+zz))*scale.y; r.v[6]=(2.0F*(yz+wx))*scale.y;
    r.v[8]=(2.0F*(xz+wy))*scale.z; r.v[9]=(2.0F*(yz-wx))*scale.z; r.v[10]=(1.0F-2.0F*(xx+yy))*scale.z;
    r.v[12]=p.x; r.v[13]=p.y; r.v[14]=p.z;
    return r;
}

struct GlFunctions {
#define MRM_GL_TYPES(X) \
    X(GetStringFn, GetString) X(GetIntegervFn, GetIntegerv) X(CreateShaderFn, CreateShader) X(ShaderSourceFn, ShaderSource) \
    X(CompileShaderFn, CompileShader) X(GetShaderivFn, GetShaderiv) X(GetShaderInfoLogFn, GetShaderInfoLog) X(CreateProgramFn, CreateProgram) \
    X(AttachShaderFn, AttachShader) X(LinkProgramFn, LinkProgram) X(GetProgramivFn, GetProgramiv) X(GetProgramInfoLogFn, GetProgramInfoLog) \
    X(DeleteShaderFn, DeleteShader) X(DeleteProgramFn, DeleteProgram) X(UseProgramFn, UseProgram) X(GetUniformLocationFn, GetUniformLocation) \
    X(UniformMatrix4fvFn, UniformMatrix4fv) X(Uniform4fFn, Uniform4f) X(Uniform1fFn, Uniform1f) X(Uniform1iFn, Uniform1i) \
    X(GenVertexArraysFn, GenVertexArrays) X(DeleteVertexArraysFn, DeleteVertexArrays) X(BindVertexArrayFn, BindVertexArray) X(GenBuffersFn, GenBuffers) X(DeleteBuffersFn, DeleteBuffers) X(BindBufferFn, BindBuffer) X(BufferDataFn, BufferData) \
    X(EnableVertexAttribArrayFn, EnableVertexAttribArray) X(VertexAttribPointerFn, VertexAttribPointer) X(VertexAttribDivisorFn, VertexAttribDivisor) \
    X(DrawElementsFn, DrawElements) X(DrawArraysFn, DrawArrays) X(DrawElementsInstancedFn, DrawElementsInstanced) X(EnableFn, Enable) X(DisableFn, Disable) X(BlendFuncFn, BlendFunc) X(DepthFuncFn, DepthFunc) X(DepthMaskFn, DepthMask) X(ClearColorFn, ClearColor) X(ClearFn, Clear) X(ViewportFn, Viewport) X(LineWidthFn, LineWidth)
    using GetStringFn = const GLubyte* (*)(GLenum); using GetIntegervFn = void (*)(GLenum, GLint*);
    using CreateShaderFn = GLuint (*)(GLenum); using ShaderSourceFn = void (*)(GLuint, GLsizei, const GLchar* const*, const GLint*); using CompileShaderFn = void (*)(GLuint); using GetShaderivFn = void (*)(GLuint, GLenum, GLint*); using GetShaderInfoLogFn = void (*)(GLuint, GLsizei, GLsizei*, GLchar*);
    using CreateProgramFn = GLuint (*)(); using AttachShaderFn = void (*)(GLuint, GLuint); using LinkProgramFn = void (*)(GLuint); using GetProgramivFn = void (*)(GLuint, GLenum, GLint*); using GetProgramInfoLogFn = void (*)(GLuint, GLsizei, GLsizei*, GLchar*);
    using DeleteShaderFn = void (*)(GLuint); using DeleteProgramFn = void (*)(GLuint); using UseProgramFn = void (*)(GLuint); using GetUniformLocationFn = GLint (*)(GLuint, const GLchar*);
    using UniformMatrix4fvFn = void (*)(GLint, GLsizei, GLboolean, const GLfloat*); using Uniform4fFn = void (*)(GLint, GLfloat, GLfloat, GLfloat, GLfloat); using Uniform1fFn = void (*)(GLint, GLfloat); using Uniform1iFn = void (*)(GLint, GLint);
    using GenVertexArraysFn = void (*)(GLsizei, GLuint*); using DeleteVertexArraysFn = void (*)(GLsizei, const GLuint*); using BindVertexArrayFn = void (*)(GLuint); using GenBuffersFn = void (*)(GLsizei, GLuint*); using DeleteBuffersFn = void (*)(GLsizei, const GLuint*); using BindBufferFn = void (*)(GLenum, GLuint); using BufferDataFn = void (*)(GLenum, GLsizeiptr, const void*, GLenum);
    using EnableVertexAttribArrayFn = void (*)(GLuint); using VertexAttribPointerFn = void (*)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*); using VertexAttribDivisorFn = void (*)(GLuint, GLuint); using DrawElementsFn = void (*)(GLenum, GLsizei, GLenum, const void*); using DrawArraysFn = void (*)(GLenum, GLint, GLsizei); using DrawElementsInstancedFn = void (*)(GLenum, GLsizei, GLenum, const void*, GLsizei);
    using EnableFn = void (*)(GLenum); using DisableFn = void (*)(GLenum); using BlendFuncFn = void (*)(GLenum, GLenum); using DepthFuncFn = void (*)(GLenum); using DepthMaskFn = void (*)(GLboolean); using ClearColorFn = void (*)(GLfloat, GLfloat, GLfloat, GLfloat); using ClearFn = void (*)(GLbitfield); using ViewportFn = void (*)(GLint, GLint, GLsizei, GLsizei); using LineWidthFn = void (*)(GLfloat);
#define MRM_GL_DECLARE(type, name) type name##_ = nullptr;
    MRM_GL_TYPES(MRM_GL_DECLARE)
#undef MRM_GL_DECLARE
    bool load() noexcept {
#define MRM_GL_LOAD(type, name) name##_ = reinterpret_cast<type>(SDL_GL_GetProcAddress("gl" #name)); if (name##_ == nullptr) return false;
        MRM_GL_TYPES(MRM_GL_LOAD)
#undef MRM_GL_LOAD
        return true;
    }
#undef MRM_GL_TYPES
};

struct Mesh { GLuint vao{0U}; GLuint vbo{0U}; GLuint ebo{0U}; GLsizei count{0}; };
struct Instance { float model[16]{}; float color[4]{}; };

constexpr const char* kInstanceVs = R"GLSL(#version 330 core
layout(location=0) in vec3 p; layout(location=1) in vec3 n; layout(location=2) in mat4 m; layout(location=6) in vec4 c;
uniform mat4 vp; out vec3 normal; out vec4 color;
void main(){normal=mat3(m)*n;color=c;gl_Position=vp*m*vec4(p,1.0);})GLSL";
constexpr const char* kInstanceFs = R"GLSL(#version 330 core
in vec3 normal; in vec4 color; out vec4 out_color;
void main(){float l=0.28+0.72*max(dot(normalize(normal),normalize(vec3(.45,.85,.35))),0.0);out_color=vec4(color.rgb*l+vec3(.035),color.a);})GLSL";
constexpr const char* kStaticVs = R"GLSL(#version 330 core
layout(location=0) in vec3 p; layout(location=1) in vec3 n; uniform mat4 vp; uniform mat4 model; out vec3 normal; out vec3 pos;
void main(){normal=mat3(model)*n;pos=(model*vec4(p,1.0)).xyz;gl_Position=vp*model*vec4(p,1.0);})GLSL";
constexpr const char* kStaticFs = R"GLSL(#version 330 core
in vec3 normal; in vec3 pos; uniform vec4 color; uniform float time; uniform float speed; uniform int kind; out vec4 out_color;
void main(){float l=.30+.70*max(dot(normalize(normal),normalize(vec3(.45,.85,.35))),0.0);vec3 c=color.rgb*l;if(kind==1){float belt=step(.5,fract((pos.x+pos.z)*1.7+time*speed));float chevron=step(.52,fract((pos.x-pos.z)*3.0+time*speed));c=mix(c,vec3(.12,.14,.16),.35);c=mix(c,vec3(.39,.45,.54),belt*chevron*.8);}out_color=vec4(c,color.a);})GLSL";
constexpr const char* kLineVs = R"GLSL(#version 330 core
layout(location=0) in vec3 p; layout(location=1) in vec4 c; uniform mat4 vp; out vec4 vertex_color; void main(){vertex_color=c;gl_Position=vp*vec4(p,1.0);})GLSL";
constexpr const char* kLineFs = R"GLSL(#version 330 core
in vec4 vertex_color; out vec4 out_color; void main(){out_color=vertex_color;})GLSL";
constexpr const char* kSkyVs = R"GLSL(#version 330 core
out vec2 uv; void main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);uv=p;gl_Position=vec4(p*2.0-1.0,.999,1.0);})GLSL";
constexpr const char* kSkyFs = R"GLSL(#version 330 core
in vec2 uv; out vec4 out_color; void main(){out_color=vec4(mix(vec3(.22,.34,.48),vec3(.035,.08,.16),clamp(uv.y,0.0,1.0)),1.0);})GLSL";

GLuint shader(GlFunctions& gl, GLenum type, const char* source) noexcept {
    const GLuint s=gl.CreateShader_(type); if(s==0U)return 0U; const GLchar* src=source; gl.ShaderSource_(s,1,&src,nullptr); gl.CompileShader_(s); GLint ok=0; gl.GetShaderiv_(s,GL_COMPILE_STATUS,&ok); if(ok==GL_FALSE){gl.DeleteShader_(s);return 0U;} return s;
}
GLuint program(GlFunctions& gl, const char* vs, const char* fs) noexcept {
    const GLuint v=shader(gl,GL_VERTEX_SHADER,vs), f=shader(gl,GL_FRAGMENT_SHADER,fs); if(v==0U||f==0U){if(v)gl.DeleteShader_(v);if(f)gl.DeleteShader_(f);return 0U;} const GLuint p=gl.CreateProgram_(); gl.AttachShader_(p,v);gl.AttachShader_(p,f);gl.LinkProgram_(p);gl.DeleteShader_(v);gl.DeleteShader_(f);GLint ok=0;gl.GetProgramiv_(p,GL_LINK_STATUS,&ok);if(ok==GL_FALSE){gl.DeleteProgram_(p);return 0U;}return p;
}
Mesh mesh(GlFunctions& gl, const std::vector<float>& data, const std::vector<std::uint32_t>& indices) noexcept {
    Mesh m{};gl.GenVertexArrays_(1,&m.vao);gl.GenBuffers_(1,&m.vbo);gl.GenBuffers_(1,&m.ebo);gl.BindVertexArray_(m.vao);gl.BindBuffer_(GL_ARRAY_BUFFER,m.vbo);gl.BufferData_(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(data.size()*sizeof(float)),data.data(),GL_STATIC_DRAW);gl.BindBuffer_(GL_ELEMENT_ARRAY_BUFFER,m.ebo);gl.BufferData_(GL_ELEMENT_ARRAY_BUFFER,static_cast<GLsizeiptr>(indices.size()*sizeof(std::uint32_t)),indices.data(),GL_STATIC_DRAW);gl.EnableVertexAttribArray_(0);gl.VertexAttribPointer_(0,3,GL_FLOAT,GL_FALSE,6*sizeof(float),nullptr);gl.EnableVertexAttribArray_(1);gl.VertexAttribPointer_(1,3,GL_FLOAT,GL_FALSE,6*sizeof(float),reinterpret_cast<const void*>(3*sizeof(float)));m.count=static_cast<GLsizei>(indices.size());return m;
}
void destroy_mesh(GlFunctions& gl, Mesh& m) noexcept {if(m.ebo)gl.DeleteBuffers_(1,&m.ebo);if(m.vbo)gl.DeleteBuffers_(1,&m.vbo);if(m.vao)gl.DeleteVertexArrays_(1,&m.vao);m=Mesh{};}
void cube(std::vector<float>& v,std::vector<std::uint32_t>& i) {const float d[]={-1,-1,-1,0,0,-1,1,-1,-1,0,0,-1,1,1,-1,0,0,-1,-1,1,-1,0,0,-1,-1,-1,1,0,0,1,1,-1,1,0,0,1,1,1,1,0,0,1,-1,1,1,0,0,1,-1,-1,-1,-1,0,0,-1,1,-1,-1,0,0,-1,1,1,-1,0,0,-1,-1,1,-1,0,0,1,-1,-1,1,0,0,1,1,-1,1,0,0,1,1,1,1,0,0,1,-1,1,1,0,0,-1,-1,-1,0,-1,0,-1,-1,1,0,-1,0,1,-1,1,0,-1,0,1,-1,-1,0,-1,0,-1,1,-1,0,1,0,-1,1,1,0,1,0,1,1,1,0,1,0,1,1,-1,0,1,0};v.assign(d,d+sizeof(d)/sizeof(float));i={0,1,2,2,3,0,4,6,5,6,4,7,8,9,10,10,11,8,12,14,13,14,12,15,16,17,18,18,19,16,20,22,21,22,20,23};}
void sphere(std::vector<float>& v,std::vector<std::uint32_t>& i) {constexpr unsigned rings=12,slices=24;for(unsigned r=0;r<=rings;++r){const float y=std::cos(3.14159265F*static_cast<float>(r)/rings),s=std::sin(3.14159265F*static_cast<float>(r)/rings);for(unsigned c=0;c<=slices;++c){const float a=6.2831853F*static_cast<float>(c)/slices,x=s*std::cos(a),z=s*std::sin(a);v.insert(v.end(),{x,y,z,x,y,z});}}for(unsigned r=0;r<rings;++r)for(unsigned c=0;c<slices;++c){const unsigned a=r*(slices+1)+c,b=a+slices+1;i.insert(i.end(),{a,b,a+1,b,b+1,a+1});}}

struct Impl { GlFunctions gl{}; GLuint instance_program{0},static_program{0},line_program{0},sky_program{0},instance_buffer{0},line_buffer{0},line_vao{0}; Mesh sphere_mesh{},cube_mesh{}; GLint instance_vp{-1},static_vp{-1},static_model{-1},static_color{-1},static_time{-1},static_speed{-1},static_kind{-1},line_vp{-1},line_color{-1}; std::string name; bool initialized{false}; };
#endif
}

struct GlRendererState {
#if defined(MRM_UI_RENDER_REAL_DEPS)
    Impl impl{};
#endif
};

GlRendererState* create_gl_renderer() noexcept { try { return new GlRendererState{}; } catch (...) { return nullptr; } }
void destroy_gl_renderer(GlRendererState* state) noexcept {
#if defined(MRM_UI_RENDER_REAL_DEPS)
    if(state && state->impl.initialized && SDL_GL_GetCurrentContext()!=nullptr){auto& g=state->impl.gl;destroy_mesh(g,state->impl.sphere_mesh);destroy_mesh(g,state->impl.cube_mesh);if(state->impl.instance_buffer)g.DeleteBuffers_(1,&state->impl.instance_buffer);if(state->impl.line_buffer)g.DeleteBuffers_(1,&state->impl.line_buffer);if(state->impl.line_vao)g.DeleteVertexArrays_(1,&state->impl.line_vao);for(const GLuint p:{state->impl.instance_program,state->impl.static_program,state->impl.line_program,state->impl.sky_program})if(p)g.DeleteProgram_(p);}
#endif
    delete state;
}
bool initialize_gl_renderer(GlRendererState* state) noexcept {
#if !defined(MRM_UI_RENDER_REAL_DEPS)
    (void)state;return false;
#else
    if (!state || state->impl.initialized || SDL_GL_GetCurrentContext() == nullptr) return false;
    auto& x = state->impl;
    if (!x.gl.load()) return false;
    const auto* n = x.gl.GetString_(GL_RENDERER);
    if (n != nullptr) x.name = reinterpret_cast<const char*>(n);
    x.instance_program = program(x.gl, kInstanceVs, kInstanceFs);
    x.static_program = program(x.gl, kStaticVs, kStaticFs);
    x.line_program = program(x.gl, kLineVs, kLineFs);
    x.sky_program = program(x.gl, kSkyVs, kSkyFs);
    if (!x.instance_program || !x.static_program || !x.line_program || !x.sky_program) return false;
    std::vector<float> v; std::vector<std::uint32_t> i;
    sphere(v, i); x.sphere_mesh = mesh(x.gl, v, i); v.clear(); i.clear();
    cube(v, i); x.cube_mesh = mesh(x.gl, v, i);
    x.gl.GenBuffers_(1, &x.instance_buffer); x.gl.GenBuffers_(1, &x.line_buffer); x.gl.GenVertexArrays_(1, &x.line_vao);
    x.gl.BindVertexArray_(x.line_vao); x.gl.BindBuffer_(GL_ARRAY_BUFFER, x.line_buffer);
    x.gl.EnableVertexAttribArray_(0); x.gl.VertexAttribPointer_(0,3,GL_FLOAT,GL_FALSE,7*sizeof(float),nullptr);
    x.gl.EnableVertexAttribArray_(1); x.gl.VertexAttribPointer_(1,4,GL_FLOAT,GL_FALSE,7*sizeof(float),reinterpret_cast<const void*>(3*sizeof(float)));
    x.instance_vp = x.gl.GetUniformLocation_(x.instance_program, "vp");
    x.static_vp = x.gl.GetUniformLocation_(x.static_program, "vp");
    x.static_model = x.gl.GetUniformLocation_(x.static_program, "model");
    x.static_color = x.gl.GetUniformLocation_(x.static_program, "color");
    x.static_time = x.gl.GetUniformLocation_(x.static_program, "time");
    x.static_speed = x.gl.GetUniformLocation_(x.static_program, "speed");
    x.static_kind = x.gl.GetUniformLocation_(x.static_program, "kind");
    x.line_vp = x.gl.GetUniformLocation_(x.line_program, "vp");
    x.line_color = x.gl.GetUniformLocation_(x.line_program, "color");
    x.initialized = true;
    return true;
#endif
}

void render_gl_renderer(GlRendererState* state,const RenderSceneSnapshot& scene,const std::vector<DebugLine>& lines,const std::vector<DebugVolume>& volumes,const OrbitCameraState& camera,float elapsed_seconds) noexcept {
#if !defined(MRM_UI_RENDER_REAL_DEPS)
    (void)state;(void)scene;(void)lines;(void)volumes;(void)camera;(void)elapsed_seconds;
#else
    if (!state || !state->impl.initialized) return;
    auto& x = state->impl; auto& g = x.gl;
    SDL_Window* w = SDL_GL_GetCurrentWindow(); int width = 1280; int height = 720;
    if (w != nullptr) SDL_GetWindowSizeInPixels(w, &width, &height);
    width = std::max(width, 1); height = std::max(height, 1);
    g.Viewport_(0, 0, width, height); g.ClearColor_(.03F, .06F, .11F, 1.0F);
    g.Clear_(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT); g.UseProgram_(x.sky_program);
    g.Disable_(GL_DEPTH_TEST); g.BindVertexArray_(x.sphere_mesh.vao); g.DrawArrays_(GL_TRIANGLES, 0, 3); g.Enable_(GL_DEPTH_TEST);
    const Vec3 target{camera.target.x + camera.pan.x, camera.target.y + camera.pan.y, camera.target.z + camera.pan.z};
    const float cp = std::cos(camera.pitch); const float sp = std::sin(camera.pitch);
    const Vec3 eye{target.x + camera.distance * cp * std::cos(camera.yaw), target.y + camera.distance * sp, target.z + camera.distance * cp * std::sin(camera.yaw)};
    const Mat4 vp = multiply(perspective(static_cast<float>(width) / height), look_at(eye, target));
    g.UseProgram_(x.instance_program);g.UniformMatrix4fv_(x.instance_vp,1,GL_FALSE,vp.v);
    const auto upload_instances = [&](const Mesh& m, const std::vector<Instance>& d) {
        if (d.empty()) return;
        g.BindVertexArray_(m.vao); g.BindBuffer_(GL_ARRAY_BUFFER, x.instance_buffer);
        g.BufferData_(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(d.size() * sizeof(Instance)), d.data(), GL_STREAM_DRAW);
        for (GLuint c = 0; c < 4; ++c) { const GLuint loc = 2 + c; g.EnableVertexAttribArray_(loc); g.VertexAttribPointer_(loc, 4, GL_FLOAT, GL_FALSE, sizeof(Instance), reinterpret_cast<const void*>(c * 4 * sizeof(float))); g.VertexAttribDivisor_(loc, 1); }
        g.EnableVertexAttribArray_(6); g.VertexAttribPointer_(6, 4, GL_FLOAT, GL_FALSE, sizeof(Instance), reinterpret_cast<const void*>(16 * sizeof(float))); g.VertexAttribDivisor_(6, 1);
        g.DrawElementsInstanced_(GL_TRIANGLES, m.count, GL_UNSIGNED_INT, nullptr, static_cast<GLsizei>(d.size()));
    };
    std::vector<Instance> balls; balls.reserve(scene.balls.size());
    for (const auto& it : scene.balls) { Instance q{}; const Mat4 mm = model_matrix(it.position, Vec3{it.radius, it.radius, it.radius}); std::memcpy(q.model, mm.v, sizeof(mm.v)); q.color[0]=it.color.r; q.color[1]=it.color.g; q.color[2]=it.color.b; q.color[3]=it.color.a; balls.push_back(q); }
    std::vector<Instance> boxes; boxes.reserve(scene.boxes.size());
    for (const auto& it : scene.boxes) { Instance q{}; const Mat4 mm = model_matrix(it.position, it.half_extents, it.rotation); std::memcpy(q.model, mm.v, sizeof(mm.v)); q.color[0]=it.color.r; q.color[1]=it.color.g; q.color[2]=it.color.b; q.color[3]=it.color.a; boxes.push_back(q); }
    upload_instances(x.sphere_mesh, balls); upload_instances(x.cube_mesh, boxes);
    g.UseProgram_(x.static_program); g.UniformMatrix4fv_(x.static_vp,1,GL_FALSE,vp.v);
    const auto draw_static = [&](bool transparent) {
        for (const auto& data : scene.static_meshes) {
            const bool is_transparent = data.translucent || data.alpha < .99F;
            if (is_transparent != transparent || data.positions.size() < 9U || data.indices.size() < 3U) continue;
            std::vector<float> vertices(data.positions.size() * 2U, 0.0F);
            std::vector<float> normals(data.positions.size(), 0.0F);
            const bool supplied_normals = data.normals.size() == data.positions.size();
            if (supplied_normals) normals = data.normals;
            else {
                for (std::size_t t = 0; t + 2U < data.indices.size(); t += 3U) {
                    const std::uint32_t ia=data.indices[t]*3U, ib=data.indices[t+1U]*3U, ic=data.indices[t+2U]*3U;
                    if (ic+2U >= data.positions.size() || ib+2U >= data.positions.size()) continue;
                    const Vec3 a{data.positions[ia],data.positions[ia+1U],data.positions[ia+2U]};
                    const Vec3 b{data.positions[ib],data.positions[ib+1U],data.positions[ib+2U]};
                    const Vec3 c{data.positions[ic],data.positions[ic+1U],data.positions[ic+2U]};
                    const Vec3 u{b.x-a.x,b.y-a.y,b.z-a.z}, v{c.x-a.x,c.y-a.y,c.z-a.z};
                    const Vec3 n{u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
                    for (const std::uint32_t index : {ia,ib,ic}) { normals[index] += n.x; normals[index+1U] += n.y; normals[index+2U] += n.z; }
                }
            }
            for (std::size_t vertex=0U; vertex<data.positions.size()/3U; ++vertex) {
                const std::size_t p=vertex*3U; const float length=std::sqrt(normals[p]*normals[p]+normals[p+1U]*normals[p+1U]+normals[p+2U]*normals[p+2U]);
                if (length < 1.0e-6F) { normals[p]=0.0F; normals[p+1U]=1.0F; normals[p+2U]=0.0F; }
                else { normals[p]/=length; normals[p+1U]/=length; normals[p+2U]/=length; }
                vertices[vertex*6U]=data.positions[p]; vertices[vertex*6U+1U]=data.positions[p+1U]; vertices[vertex*6U+2U]=data.positions[p+2U];
                vertices[vertex*6U+3U]=normals[p]; vertices[vertex*6U+4U]=normals[p+1U]; vertices[vertex*6U+5U]=normals[p+2U];
            }
            GLuint vao=0,vbo=0,ebo=0; g.GenVertexArrays_(1,&vao); g.GenBuffers_(1,&vbo); g.GenBuffers_(1,&ebo); g.BindVertexArray_(vao);
            g.BindBuffer_(GL_ARRAY_BUFFER,vbo); g.BufferData_(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(vertices.size()*sizeof(float)),vertices.data(),GL_STREAM_DRAW);
            g.BindBuffer_(GL_ELEMENT_ARRAY_BUFFER,ebo); g.BufferData_(GL_ELEMENT_ARRAY_BUFFER,static_cast<GLsizeiptr>(data.indices.size()*sizeof(std::uint32_t)),data.indices.data(),GL_STREAM_DRAW);
            g.EnableVertexAttribArray_(0); g.VertexAttribPointer_(0,3,GL_FLOAT,GL_FALSE,6*sizeof(float),nullptr); g.EnableVertexAttribArray_(1); g.VertexAttribPointer_(1,3,GL_FLOAT,GL_FALSE,6*sizeof(float),reinterpret_cast<const void*>(3*sizeof(float)));
            const Mat4 id=identity(); g.UniformMatrix4fv_(x.static_model,1,GL_FALSE,id.v); g.Uniform4f_(x.static_color,data.color.r,data.color.g,data.color.b,is_transparent?std::min(data.alpha,.65F):data.alpha); g.Uniform1f_(x.static_time,elapsed_seconds); g.Uniform1f_(x.static_speed,data.conveyor_speed); g.Uniform1i_(x.static_kind,static_cast<GLint>(data.material_kind));
            g.DrawElements_(GL_TRIANGLES,static_cast<GLsizei>(data.indices.size()),GL_UNSIGNED_INT,nullptr); g.DeleteBuffers_(1,&ebo); g.DeleteBuffers_(1,&vbo); g.DeleteVertexArrays_(1,&vao);
        }
    };
    g.Disable_(GL_BLEND); g.DepthMask_(GL_TRUE); draw_static(false);
    g.UseProgram_(x.line_program); g.UniformMatrix4fv_(x.line_vp,1,GL_FALSE,vp.v); g.BindVertexArray_(x.line_vao); g.BindBuffer_(GL_ARRAY_BUFFER,x.line_buffer);
    std::vector<float> line_vertices; line_vertices.reserve(lines.size()*14U);
    for (const auto& line : lines) { for (const Vec3& p : {line.from,line.to}) { line_vertices.insert(line_vertices.end(), {p.x,p.y,p.z,line.color.r,line.color.g,line.color.b,line.color.a}); } }
    if (!line_vertices.empty()) { g.BufferData_(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(line_vertices.size()*sizeof(float)),line_vertices.data(),GL_STREAM_DRAW); g.Enable_(GL_BLEND); g.BlendFunc_(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA); g.LineWidth_(1.0F); g.DrawArrays_(GL_LINES,0,static_cast<GLsizei>(line_vertices.size()/7U)); }
    g.DepthMask_(GL_FALSE); draw_static(true);
    g.UseProgram_(x.instance_program); g.UniformMatrix4fv_(x.instance_vp,1,GL_FALSE,vp.v);
    for (const auto& volume:volumes){Instance q{};const Mat4 mm=model_matrix(volume.center,volume.half_extents);std::memcpy(q.model,mm.v,sizeof(mm.v));q.color[0]=volume.color.r;q.color[1]=volume.color.g;q.color[2]=volume.color.b;q.color[3]=std::max(volume.color.a,.15F);g.BindVertexArray_(x.cube_mesh.vao);g.BindBuffer_(GL_ARRAY_BUFFER,x.instance_buffer);g.BufferData_(GL_ARRAY_BUFFER,sizeof(q),&q,GL_STREAM_DRAW);for(GLuint c=0;c<4;++c){const GLuint loc=2+c;g.EnableVertexAttribArray_(loc);g.VertexAttribPointer_(loc,4,GL_FLOAT,GL_FALSE,sizeof(Instance),reinterpret_cast<const void*>(c*4*sizeof(float)));g.VertexAttribDivisor_(loc,1);}g.EnableVertexAttribArray_(6);g.VertexAttribPointer_(6,4,GL_FLOAT,GL_FALSE,sizeof(Instance),reinterpret_cast<const void*>(16*sizeof(float)));g.VertexAttribDivisor_(6,1);g.DrawElementsInstanced_(GL_TRIANGLES,x.cube_mesh.count,GL_UNSIGNED_INT,nullptr,1);}
    g.DepthMask_(GL_TRUE); g.Disable_(GL_BLEND); g.BindVertexArray_(0);
#endif
}

std::string_view gl_renderer_name(const GlRendererState* state) noexcept {
#if defined(MRM_UI_RENDER_REAL_DEPS)
    return state?std::string_view(state->impl.name):std::string_view{};
#else
    (void)state;return {};
#endif
}
} // namespace mrm::ui_render::detail
