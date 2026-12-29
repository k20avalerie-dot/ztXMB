// Part of zrn-xmb, not of ps3-xmb. SPDX-License-Identifier: GPL-2.0-or-later
//
// The few classes of Qt Gui and Qt OpenGL that the files of ps3-xmb use, so that they compile
// unchanged with Qt Core alone. The EGL context belongs to the shell; it is OpenGL 4.2 core,
// which is all the generated shaders need, although their header asks for 4.3.
#pragma once
#include "wave_programs.h"
#include <EGL/egl.h>
#include <GL/glcorearb.h>
#include <QByteArray>
#include <QRegularExpression>
#include <QSize>
#include <QString>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#define ZRN_GL_FUNCTIONS(X) \
    X(glActiveTexture, PFNGLACTIVETEXTUREPROC) \
    X(glAttachShader, PFNGLATTACHSHADERPROC) \
    X(glBindBuffer, PFNGLBINDBUFFERPROC) \
    X(glBindBufferBase, PFNGLBINDBUFFERBASEPROC) \
    X(glBindFramebuffer, PFNGLBINDFRAMEBUFFERPROC) \
    X(glBindSampler, PFNGLBINDSAMPLERPROC) \
    X(glBindTexture, PFNGLBINDTEXTUREPROC) \
    X(glBindVertexArray, PFNGLBINDVERTEXARRAYPROC) \
    X(glBlendColor, PFNGLBLENDCOLORPROC) \
    X(glBlendEquation, PFNGLBLENDEQUATIONPROC) \
    X(glBlendFunc, PFNGLBLENDFUNCPROC) \
    X(glBlitFramebuffer, PFNGLBLITFRAMEBUFFERPROC) \
    X(glBufferData, PFNGLBUFFERDATAPROC) \
    X(glCheckFramebufferStatus, PFNGLCHECKFRAMEBUFFERSTATUSPROC) \
    X(glClear, PFNGLCLEARPROC) \
    X(glClearColor, PFNGLCLEARCOLORPROC) \
    X(glClientWaitSync, PFNGLCLIENTWAITSYNCPROC) \
    X(glColorMask, PFNGLCOLORMASKPROC) \
    X(glCompileShader, PFNGLCOMPILESHADERPROC) \
    X(glCreateProgram, PFNGLCREATEPROGRAMPROC) \
    X(glCreateShader, PFNGLCREATESHADERPROC) \
    X(glDeleteBuffers, PFNGLDELETEBUFFERSPROC) \
    X(glDeleteFramebuffers, PFNGLDELETEFRAMEBUFFERSPROC) \
    X(glDeleteProgram, PFNGLDELETEPROGRAMPROC) \
    X(glDeleteSamplers, PFNGLDELETESAMPLERSPROC) \
    X(glDeleteShader, PFNGLDELETESHADERPROC) \
    X(glDeleteSync, PFNGLDELETESYNCPROC) \
    X(glDeleteTextures, PFNGLDELETETEXTURESPROC) \
    X(glDeleteVertexArrays, PFNGLDELETEVERTEXARRAYSPROC) \
    X(glDisable, PFNGLDISABLEPROC) \
    X(glDrawArrays, PFNGLDRAWARRAYSPROC) \
    X(glDrawArraysInstanced, PFNGLDRAWARRAYSINSTANCEDPROC) \
    X(glDrawElements, PFNGLDRAWELEMENTSPROC) \
    X(glEnable, PFNGLENABLEPROC) \
    X(glEnableVertexAttribArray, PFNGLENABLEVERTEXATTRIBARRAYPROC) \
    X(glFenceSync, PFNGLFENCESYNCPROC) \
    X(glFlush, PFNGLFLUSHPROC) \
    X(glFramebufferTexture2D, PFNGLFRAMEBUFFERTEXTURE2DPROC) \
    X(glGenBuffers, PFNGLGENBUFFERSPROC) \
    X(glGenFramebuffers, PFNGLGENFRAMEBUFFERSPROC) \
    X(glGenSamplers, PFNGLGENSAMPLERSPROC) \
    X(glGenTextures, PFNGLGENTEXTURESPROC) \
    X(glGenVertexArrays, PFNGLGENVERTEXARRAYSPROC) \
    X(glGenerateMipmap, PFNGLGENERATEMIPMAPPROC) \
    X(glGetBufferSubData, PFNGLGETBUFFERSUBDATAPROC) \
    X(glGetError, PFNGLGETERRORPROC) \
    X(glGetIntegerv, PFNGLGETINTEGERVPROC) \
    X(glGetProgramInfoLog, PFNGLGETPROGRAMINFOLOGPROC) \
    X(glGetProgramiv, PFNGLGETPROGRAMIVPROC) \
    X(glGetShaderInfoLog, PFNGLGETSHADERINFOLOGPROC) \
    X(glGetShaderiv, PFNGLGETSHADERIVPROC) \
    X(glGetUniformLocation, PFNGLGETUNIFORMLOCATIONPROC) \
    X(glLinkProgram, PFNGLLINKPROGRAMPROC) \
    X(glPixelStorei, PFNGLPIXELSTOREIPROC) \
    X(glReadPixels, PFNGLREADPIXELSPROC) \
    X(glSamplerParameterf, PFNGLSAMPLERPARAMETERFPROC) \
    X(glSamplerParameteri, PFNGLSAMPLERPARAMETERIPROC) \
    X(glShaderSource, PFNGLSHADERSOURCEPROC) \
    X(glTexImage2D, PFNGLTEXIMAGE2DPROC) \
    X(glTexParameteri, PFNGLTEXPARAMETERIPROC) \
    X(glUniform2f, PFNGLUNIFORM2FPROC) \
    X(glUniform4f, PFNGLUNIFORM4FPROC) \
    X(glUseProgram, PFNGLUSEPROGRAMPROC) \
    X(glVertexAttribDivisor, PFNGLVERTEXATTRIBDIVISORPROC) \
    X(glVertexAttribPointer, PFNGLVERTEXATTRIBPOINTERPROC) \
    X(glViewport, PFNGLVIEWPORTPROC)

class QOpenGLFunctions_4_3_Core {
public:
#define X(name, type) type name = nullptr;
    ZRN_GL_FUNCTIONS(X)
#undef X
    bool initializeOpenGLFunctions() {
#define X(name, type) name = reinterpret_cast<type>(eglGetProcAddress(#name)); if (!name) return false;
        ZRN_GL_FUNCTIONS(X)
#undef X
        GLint major = 0, minor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        #ifdef __APPLE__
        ::glPrimitiveRestartIndex(0xffff);
        return major * 10 + minor >= 41;   // see lowerToGl41()
#else
        return major * 10 + minor >= 42;
#endif
    }
};

// Always 8-bit RGBA, rows without padding.
class QImage {
public:
    enum Format { Format_RGBA8888, Format_RGB32 };
    QImage() = default;
    explicit QImage(const QString&) {}   // other file formats: none in the firmware's set
    QImage(int width, int height, Format) : size_(width, height), data_(size_t(width) * size_t(height) * 4) {}
    QImage(QSize size, Format format) : QImage(size.width(), size.height(), format) {}
    bool isNull() const { return data_.empty(); }
    int width() const { return size_.width(); }
    int height() const { return size_.height(); }
    QSize size() const { return size_; }
    const uint8_t* constBits() const { return data_.data(); }
    uint8_t* bits() { return data_.data(); }
    uint8_t* scanLine(int y) { return data_.data() + size_t(y) * size_t(width()) * 4; }
    QImage convertToFormat(Format) const { return *this; }
    QImage flipped(Qt::Orientation) const {   // upside down
        QImage out = *this;
        for (int y = 0; y < height(); ++y)
            std::memcpy(out.scanLine(y), constBits() + size_t(height() - 1 - y) * size_t(width()) * 4, size_t(width()) * 4);
        return out;
    }
private:
    QSize size_;
    std::vector<uint8_t> data_;
};

struct QVector2D { float x, y; QVector2D(float a, float b) : x(a), y(b) {} };
struct QVector4D { float x, y, z, w; QVector4D(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {} };

// Stored by columns; built from 16 values in rows, as in Qt.
class QMatrix4x4 {
public:
    QMatrix4x4() { for (int i = 0; i < 16; ++i) m_[i] = i % 5 ? 0.0f : 1.0f; }
    explicit QMatrix4x4(const float* rows) { for (int i = 0; i < 16; ++i) m_[i % 4 * 4 + i / 4] = rows[i]; }
    const float* constData() const { return m_; }
    QMatrix4x4 transposed() const { return QMatrix4x4(m_); }
    QMatrix4x4 operator*(const QMatrix4x4& b) const {
        QMatrix4x4 out;
        for (int c = 0; c < 4; ++c) for (int r = 0; r < 4; ++r) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) sum += m_[k * 4 + r] * b.m_[c * 4 + k];
            out.m_[c * 4 + r] = sum;
        }
        return out;
    }
    QMatrix4x4& operator*=(const QMatrix4x4& b) { return *this = *this * b; }
    void perspective(float degrees, float aspect, float near, float far) {
        const float cotangent = 1 / std::tan(degrees * float(M_PI) / 360), depth = far - near;
        QMatrix4x4 p;
        p.m_[0] = cotangent / aspect; p.m_[5] = cotangent;
        p.m_[10] = -(near + far) / depth; p.m_[14] = -(2 * near * far) / depth;
        p.m_[11] = -1; p.m_[15] = 0;
        *this *= p;
    }
    // Gauss-Jordan with pivoting; a singular matrix gives the identity, as in Qt.
    QMatrix4x4 inverted() const {
        double a[4][8];
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 8; ++c) a[r][c] = c < 4 ? double(m_[c * 4 + r]) : double(c - 4 == r);
        for (int c = 0; c < 4; ++c) {
            int best = c;
            for (int r = c + 1; r < 4; ++r) if (std::fabs(a[r][c]) > std::fabs(a[best][c])) best = r;
            if (a[best][c] == 0) return {};
            for (int k = 0; k < 8; ++k) std::swap(a[c][k], a[best][k]);
            const double pivot = a[c][c];
            for (int k = 0; k < 8; ++k) a[c][k] /= pivot;
            for (int r = 0; r < 4; ++r) if (r != c) {
                const double f = a[r][c];
                for (int k = 0; k < 8; ++k) a[r][k] -= f * a[c][k];
            }
        }
        QMatrix4x4 out;
        for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) out.m_[c * 4 + r] = float(a[r][c + 4]);
        return out;
    }
private:
    float m_[16];
};

#ifdef __APPLE__
// Apple's OpenGL ends at 4.1. The generated shaders need two things more: bindings in the
// source, which QOpenGLShaderProgram sets instead, and the conversion of half floats.
inline void lowerToGl41(QByteArray& source) {
    source.replace("#version 430 core\n", R"(#version 410 core
uint halfBits(float f) {   // rounds to the nearest, ties to even
    uint b = floatBitsToUint(f), sign = (b >> 16) & 0x8000u, m = b & 0x7fffffu;
    int e = int((b >> 23) & 255u), h = e - 112;
    if (e == 255) return sign | 0x7c00u | (m != 0u ? 0x200u : 0u);
    if (h >= 31) return sign | 0x7c00u;
    uint drop = 13u;
    if (h <= 0) {
        if (h < -10) return sign;
        m |= 0x800000u; drop = uint(14 - h); h = 0;
    }
    uint r = (uint(h) << 10) + (m >> drop), rest = m & ((1u << drop) - 1u), middle = 1u << (drop - 1u);
    if (rest > middle || (rest == middle && (r & 1u) != 0u)) ++r;
    return sign | r;
}
float halfValue(uint h) {
    uint sign = (h & 0x8000u) << 16, e = (h >> 10) & 31u, m = h & 1023u;
    if (e == 31u) return uintBitsToFloat(sign | 0x7f800000u | (m << 13));
    if (e == 0u) { float v = float(m) / 16777216.0; return sign != 0u ? -v : v; }
    return uintBitsToFloat(sign | ((e + 112u) << 23) | (m << 13));
}
uint packHalf2x16(vec2 v) { return halfBits(v.x) | (halfBits(v.y) << 16); }
vec2 unpackHalf2x16(uint v) { return vec2(halfValue(v & 65535u), halfValue(v >> 16)); }
)");
    static const QRegularExpression block("layout\\(std140, *binding=\\d+\\)"), sampler("layout\\(binding=\\d+\\) *");
    source = QString::fromUtf8(source).replace(block, "layout(std140)").replace(sampler, "").toUtf8();
}
#endif

class QOpenGLShader { public: enum ShaderType { Vertex, Fragment }; };

class QOpenGLShaderProgram {
public:
    QOpenGLShaderProgram() = default;
    QOpenGLShaderProgram(const QOpenGLShaderProgram&) = delete;
    QOpenGLShaderProgram& operator=(const QOpenGLShaderProgram&) = delete;
    ~QOpenGLShaderProgram() { if (program_) gl_.glDeleteProgram(program_); }
    bool addShaderFromSourceCode(QOpenGLShader::ShaderType type, QByteArray source) {
#ifdef __APPLE__
        lowerToGl41(source);
#else
        source.replace("#version 430 core", "#version 420 core");
#endif
        source_[type == QOpenGLShader::Fragment] = source;
        return true;
    }
    bool link() {   // compiles as well, unless that was done before: see wave_programs.h
        if (!gl_.initializeOpenGLFunctions()) { log_ = "OpenGL 4.2 is required"; return false; }
        program_ = gl_.glCreateProgram();
        std::string log;
        const bool ok = programs::link(program_, source_[0], source_[1], log);
        log_ = QString::fromStdString(log);
#ifdef __APPLE__
        if (ok) setBindings();
#endif
        return ok;
    }
    bool bind() { gl_.glUseProgram(program_); return program_ != 0; }
    QString log() const { return log_; }
    int uniformLocation(const char* name) const { return gl_.glGetUniformLocation(program_, name); }
    void setUniformValue(int location, const QVector4D& v) { gl_.glUniform4f(location, v.x, v.y, v.z, v.w); }
    void setUniformValue(int location, const QVector2D& v) { gl_.glUniform2f(location, v.x, v.y); }
private:
#ifdef __APPLE__
    // What the sources said with "binding=", which 4.1 does not know.
    void setBindings() {
        GLint linked = 0;
        gl_.glGetProgramiv(program_, GL_LINK_STATUS, &linked);
        if (!linked) return;   // only noted for later: see wave_programs.h
        const char* const blocks[] = {"VertexConstants", "FragmentConstants"};
        for (GLuint i = 0; i < 2; ++i)
            if (const GLuint block = ::glGetUniformBlockIndex(program_, blocks[i]); block != GL_INVALID_INDEX)
                ::glUniformBlockBinding(program_, block, i);
        GLint before = 0;
        gl_.glGetIntegerv(GL_CURRENT_PROGRAM, &before);
        gl_.glUseProgram(program_);
        for (int unit = 0; unit < 16; ++unit)
            if (const int at = uniformLocation(QByteArray("tex" + QByteArray::number(unit)).constData()); at >= 0)
                ::glUniform1i(at, unit);
        gl_.glUseProgram(GLuint(before));
    }
#endif
    QOpenGLFunctions_4_3_Core gl_;
    GLuint program_ = 0;
    QByteArray source_[2];
    QString log_;
};
