#pragma once

#if !defined(__GNUC__) && !defined(__clang__)
#include <cmath>
#endif
#include <cstddef>
#include <cstring>
#include <type_traits>

namespace s10_math {

namespace detail {
inline int min_int(int a, int b) { return a < b ? a : b; }
#if defined(__GNUC__) || defined(__clang__)
inline float sqrt_val(float x) { return __builtin_sqrtf(x); }
inline double sqrt_val(double x) { return __builtin_sqrt(x); }
inline float sin_val(float x) { return __builtin_sinf(x); }
inline double sin_val(double x) { return __builtin_sin(x); }
inline float cos_val(float x) { return __builtin_cosf(x); }
inline double cos_val(double x) { return __builtin_cos(x); }
inline float fmod_val(float x, float y) { return __builtin_fmodf(x, y); }
inline double fmod_val(double x, double y) { return __builtin_fmod(x, y); }
inline float fabs_val(float x) { return __builtin_fabsf(x); }
inline double fabs_val(double x) { return __builtin_fabs(x); }
inline bool is_nan(float x) { return __builtin_isnan(x); }
inline bool is_nan(double x) { return __builtin_isnan(x); }
inline bool is_finite(float x) { return __builtin_isfinite(x); }
inline bool is_finite(double x) { return __builtin_isfinite(x); }
#else
inline float sqrt_val(float x) { return std::sqrt(x); }
inline double sqrt_val(double x) { return std::sqrt(x); }
inline float sin_val(float x) { return std::sin(x); }
inline double sin_val(double x) { return std::sin(x); }
inline float cos_val(float x) { return std::cos(x); }
inline double cos_val(double x) { return std::cos(x); }
inline float fmod_val(float x, float y) { return std::fmod(x, y); }
inline double fmod_val(double x, double y) { return std::fmod(x, y); }
inline float fabs_val(float x) { return std::fabs(x); }
inline double fabs_val(double x) { return std::fabs(x); }
inline bool is_nan(float x) { return std::isnan(x); }
inline bool is_nan(double x) { return std::isnan(x); }
inline bool is_finite(float x) { return std::isfinite(x); }
inline bool is_finite(double x) { return std::isfinite(x); }
#endif
template <typename T>
inline void fill_val(T* dst, int n, T v) {
    for (int i = 0; i < n; ++i) dst[i] = v;
}
}  // namespace detail

using detail::cos_val;
using detail::fabs_val;
using detail::fmod_val;
using detail::is_finite;
using detail::is_nan;
using detail::sin_val;
using detail::sqrt_val;

template <typename T>
struct Vec3;
template <typename T>
struct Vec4;
template <typename T>
struct VecX;
template <typename T>
struct Mat3;
template <typename T>
struct MatX;

template <typename T>
struct RowVecProxy {
    const T* data_;
    int n_;

    int size() const { return n_; }
    const T& operator()(int i) const { return data_[i]; }

    template <typename OStream>
    friend OStream& operator<<(OStream& os, const RowVecProxy& row) {
        for (int i = 0; i < row.n_; ++i) {
            if (i > 0) os << ' ';
            os << row.data_[i];
        }
        return os;
    }
};

template <typename T>
struct CommaInitializer {
    T* dst_;
    int idx_;
    int cap_;

    CommaInitializer(T* dst, int idx, int cap) : dst_(dst), idx_(idx), cap_(cap) {}

    template <typename U, typename = std::enable_if_t<std::is_arithmetic_v<U>>>
    CommaInitializer& operator,(U val) {
        if (idx_ < cap_) dst_[idx_++] = static_cast<T>(val);
        return *this;
    }

    CommaInitializer& operator,(const Vec3<T>& src) {
        for (int i = 0; i < 3 && idx_ < cap_; ++i) dst_[idx_++] = src.v[i];
        return *this;
    }

    CommaInitializer& operator,(const Vec4<T>& src) {
        for (int i = 0; i < 4 && idx_ < cap_; ++i) dst_[idx_++] = src.v[i];
        return *this;
    }

    CommaInitializer& operator,(const VecX<T>& src) {
        const T* p = src.data();
        const int n = src.size();
        for (int i = 0; i < n && idx_ < cap_; ++i) dst_[idx_++] = p[i];
        return *this;
    }
};

// Fixed 3-vector: MUST remain trivially copyable because upstream
// MotionStateFeedback / StateBase invoke memset(this, 0, sizeof(...)) on it.
template <typename T>
struct Vec3 {
    T v[3];

    Vec3() = default;
    Vec3(T x, T y, T z) : v{x, y, z} {}

    static Vec3 Zero() { return Vec3(T(0), T(0), T(0)); }
    static Vec3 Ones() { return Vec3(T(1), T(1), T(1)); }
    static Vec3 UnitX() { return Vec3(T(1), T(0), T(0)); }
    static Vec3 UnitY() { return Vec3(T(0), T(1), T(0)); }
    static Vec3 UnitZ() { return Vec3(T(0), T(0), T(1)); }

    void setZero() {
        v[0] = T(0);
        v[1] = T(0);
        v[2] = T(0);
    }

    constexpr int size() const { return 3; }
    constexpr int rows() const { return 3; }
    constexpr int cols() const { return 1; }
    T* data() { return v; }
    const T* data() const { return v; }

    T& operator()(int i) { return v[i]; }
    const T& operator()(int i) const { return v[i]; }
    T& operator[](int i) { return v[i]; }
    const T& operator[](int i) const { return v[i]; }

    T norm() const { return detail::sqrt_val(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

    RowVecProxy<T> transpose() const { return RowVecProxy<T>{v, 3}; }

    template <typename U, typename = std::enable_if_t<std::is_arithmetic_v<U>>>
    CommaInitializer<T> operator<<(U val) {
        v[0] = static_cast<T>(val);
        return CommaInitializer<T>(v, 1, 3);
    }

    Vec3 operator-() const { return Vec3(-v[0], -v[1], -v[2]); }
    Vec3 operator+(const Vec3& o) const { return Vec3(v[0] + o.v[0], v[1] + o.v[1], v[2] + o.v[2]); }
    Vec3 operator-(const Vec3& o) const { return Vec3(v[0] - o.v[0], v[1] - o.v[1], v[2] - o.v[2]); }
    Vec3 operator*(T s) const { return Vec3(v[0] * s, v[1] * s, v[2] * s); }
    Vec3& operator+=(const Vec3& o) {
        v[0] += o.v[0];
        v[1] += o.v[1];
        v[2] += o.v[2];
        return *this;
    }
    Vec3& operator-=(const Vec3& o) {
        v[0] -= o.v[0];
        v[1] -= o.v[1];
        v[2] -= o.v[2];
        return *this;
    }
    Vec3& operator*=(T s) {
        v[0] *= s;
        v[1] *= s;
        v[2] *= s;
        return *this;
    }
};

template <typename T>
inline Vec3<T> operator*(T s, const Vec3<T>& a) {
    return a * s;
}

template <typename T>
struct Vec4 {
    T v[4];

    Vec4() = default;
    Vec4(T x, T y, T z, T w) : v{x, y, z, w} {}

    static Vec4 Zero() { return Vec4(T(0), T(0), T(0), T(0)); }
    void setZero() {
        v[0] = T(0);
        v[1] = T(0);
        v[2] = T(0);
        v[3] = T(0);
    }

    constexpr int size() const { return 4; }
    constexpr int rows() const { return 4; }
    constexpr int cols() const { return 1; }
    T* data() { return v; }
    const T* data() const { return v; }

    T& operator()(int i) { return v[i]; }
    const T& operator()(int i) const { return v[i]; }
    T& operator[](int i) { return v[i]; }
    const T& operator[](int i) const { return v[i]; }

    RowVecProxy<T> transpose() const { return RowVecProxy<T>{v, 4}; }

    VecX<T> replicate(int row_factor, int col_factor) const;

    template <typename U, typename = std::enable_if_t<std::is_arithmetic_v<U>>>
    CommaInitializer<T> operator<<(U val) {
        v[0] = static_cast<T>(val);
        return CommaInitializer<T>(v, 1, 4);
    }

    CommaInitializer<T> operator<<(const Vec3<T>& src) {
        CommaInitializer<T> init(v, 0, 4);
        init, src;
        return init;
    }
};

template <typename T>
struct ConstVecSegment {
    const T* ptr_;
    int len_;

    int size() const { return len_; }
    int rows() const { return len_; }
    const T& operator()(int i) const { return ptr_[i]; }

    operator VecX<T>() const;
};

template <typename T>
struct VecSegment {
    T* ptr_;
    int len_;

    int size() const { return len_; }
    int rows() const { return len_; }
    T& operator()(int i) { return ptr_[i]; }
    const T& operator()(int i) const { return ptr_[i]; }

    void setZero();

    VecSegment& operator=(const VecSegment& o);
    VecSegment& operator=(const ConstVecSegment<T>& o);
    VecSegment& operator=(const VecX<T>& o);

    operator VecX<T>() const;
};

template <typename T>
struct VecX {
    using Index = std::ptrdiff_t;
    static constexpr int kSboCap = 64;

    int size_ = 0;
    int heap_cap_ = 0;
    T sbo_[kSboCap]{};
    T* heap_ = nullptr;

    VecX() = default;
    ~VecX() { delete[] heap_; }
    VecX(const VecX& o);
    VecX(VecX&& o) noexcept;
    VecX& operator=(const VecX& o);
    VecX& operator=(VecX&& o) noexcept;
    explicit VecX(int n);
    VecX(const ConstVecSegment<T>& seg);
    VecX(const VecSegment<T>& seg);

    static VecX Zero(int n);
    static VecX Ones(int n);

    void resize(int n);
    void setZero();
    void setZero(int n);

    int size() const { return size_; }
    int rows() const { return size_; }
    constexpr int cols() const { return 1; }

    T* data() { return (size_ > kSboCap) ? heap_ : sbo_; }
    const T* data() const { return (size_ > kSboCap) ? heap_ : sbo_; }

    T& operator()(int i) { return data()[i]; }
    const T& operator()(int i) const { return data()[i]; }
    T& operator[](int i) { return data()[i]; }
    const T& operator[](int i) const { return data()[i]; }

    VecSegment<T> segment(int start, int len) { return VecSegment<T>{data() + start, len}; }
    ConstVecSegment<T> segment(int start, int len) const { return ConstVecSegment<T>{data() + start, len}; }

    RowVecProxy<T> transpose() const { return RowVecProxy<T>{data(), size_}; }

    T norm() const;
    T maxCoeff(Index* idx = nullptr) const;
    T minCoeff(Index* idx = nullptr) const;

    template <typename U, typename = std::enable_if_t<std::is_arithmetic_v<U>>>
    CommaInitializer<T> operator<<(U val) {
        T* p = data();
        if (size_ > 0) p[0] = static_cast<T>(val);
        return CommaInitializer<T>(p, 1, size_);
    }

    CommaInitializer<T> operator<<(const Vec3<T>& src) {
        CommaInitializer<T> init(data(), 0, size_);
        init, src;
        return init;
    }

    CommaInitializer<T> operator<<(const Vec4<T>& src) {
        CommaInitializer<T> init(data(), 0, size_);
        init, src;
        return init;
    }

    CommaInitializer<T> operator<<(const VecX<T>& src) {
        CommaInitializer<T> init(data(), 0, size_);
        init, src;
        return init;
    }

    VecX operator*(T s) const;
    VecX operator+(const VecX& o) const;
    VecX operator-(const VecX& o) const;
    VecX& operator*=(T s);
    VecX& operator+=(const VecX& o);
    VecX& operator-=(const VecX& o);
};

template <typename T>
inline VecX<T> operator*(T s, const VecX<T>& a) {
    return a * s;
}

template <typename T, typename U, typename = std::enable_if_t<std::is_arithmetic_v<U> && !std::is_same_v<T, U>>>
inline VecX<T> operator*(U s, const VecX<T>& a) {
    return a * static_cast<T>(s);
}

template <typename T, typename U, typename = std::enable_if_t<std::is_arithmetic_v<U> && !std::is_same_v<T, U>>>
inline VecX<T> operator*(const VecX<T>& a, U s) {
    return a * static_cast<T>(s);
}

template <typename T, typename U, typename = std::enable_if_t<std::is_arithmetic_v<U> && !std::is_same_v<T, U>>>
inline Vec3<T> operator*(U s, const Vec3<T>& a) {
    return a * static_cast<T>(s);
}

template <typename T, typename U, typename = std::enable_if_t<std::is_arithmetic_v<U> && !std::is_same_v<T, U>>>
inline Vec3<T> operator*(const Vec3<T>& a, U s) {
    return a * static_cast<T>(s);
}

template <typename T>
struct Mat3 {
    T m[3][3];

    Mat3() { setZero(); }

    static Mat3 Zero() {
        Mat3 res;
        res.setZero();
        return res;
    }

    static Mat3 Identity() {
        Mat3 res;
        res.setIdentity();
        return res;
    }

    void setZero() { std::memset(m, 0, sizeof(m)); }

    void setIdentity() {
        setZero();
        m[0][0] = T(1);
        m[1][1] = T(1);
        m[2][2] = T(1);
    }

    T& operator()(int r, int c) { return m[r][c]; }
    const T& operator()(int r, int c) const { return m[r][c]; }

    Mat3 inverse() const;
    Vec3<T> operator*(const Vec3<T>& x) const {
        return Vec3<T>(
            m[0][0] * x.v[0] + m[0][1] * x.v[1] + m[0][2] * x.v[2],
            m[1][0] * x.v[0] + m[1][1] * x.v[1] + m[1][2] * x.v[2],
            m[2][0] * x.v[0] + m[2][1] * x.v[1] + m[2][2] * x.v[2]);
    }
    Mat3 operator*(const Mat3& o) const;
};

template <typename T>
struct MatColProxy {
    MatX<T>* mat_;
    int col_;

    MatColProxy& operator=(const VecX<T>& v);
};

template <typename T>
struct MatRowProxy {
    MatX<T>* mat_;
    int row_;

    MatRowProxy& operator=(const RowVecProxy<T>& v);
    MatRowProxy& operator=(const VecX<T>& v);
};

template <typename T>
struct MatX {
    static constexpr int kSboCap = 128;

    int rows_ = 0;
    int cols_ = 0;
    int heap_cap_ = 0;
    T sbo_[kSboCap]{};
    T* heap_ = nullptr;

    MatX() = default;
    ~MatX() { delete[] heap_; }
    MatX(const MatX& o);
    MatX(MatX&& o) noexcept;
    MatX& operator=(const MatX& o);
    MatX& operator=(MatX&& o) noexcept;
    MatX(int r, int c);

    static MatX Zero(int r, int c) { return MatX(r, c); }

    void resize(int r, int c);
    void setZero();
    void setZero(int r, int c);

    int rows() const { return rows_; }
    int cols() const { return cols_; }

    T* data() { return (rows_ * cols_ > kSboCap) ? heap_ : sbo_; }
    const T* data() const { return (rows_ * cols_ > kSboCap) ? heap_ : sbo_; }

    T& operator()(int r, int c) { return data()[r * cols_ + c]; }
    const T& operator()(int r, int c) const { return data()[r * cols_ + c]; }

    MatColProxy<T> col(int c) { return MatColProxy<T>{this, c}; }
    MatRowProxy<T> row(int r) { return MatRowProxy<T>{this, r}; }
};

template <typename T>
VecX<T> Vec4<T>::replicate(int row_factor, int col_factor) const {
    (void)col_factor;
    VecX<T> out(4 * row_factor);
    T* dst = out.data();
    for (int r = 0; r < row_factor; ++r) {
        for (int i = 0; i < 4; ++i) dst[r * 4 + i] = v[i];
    }
    return out;
}

template <typename T>
ConstVecSegment<T>::operator VecX<T>() const {
    return VecX<T>(*this);
}

template <typename T>
void VecSegment<T>::setZero() {
    for (int i = 0; i < len_; ++i) ptr_[i] = T(0);
}

template <typename T>
VecSegment<T>& VecSegment<T>::operator=(const VecSegment& o) {
    if (this != &o) {
        const int n = detail::min_int(len_, o.len_);
        for (int i = 0; i < n; ++i) ptr_[i] = o.ptr_[i];
    }
    return *this;
}

template <typename T>
VecSegment<T>& VecSegment<T>::operator=(const ConstVecSegment<T>& o) {
    const int n = detail::min_int(len_, o.len_);
    for (int i = 0; i < n; ++i) ptr_[i] = o.ptr_[i];
    return *this;
}

template <typename T>
VecSegment<T>& VecSegment<T>::operator=(const VecX<T>& o) {
    const int n = detail::min_int(len_, o.size());
    const T* src = o.data();
    for (int i = 0; i < n; ++i) ptr_[i] = src[i];
    return *this;
}

template <typename T>
VecSegment<T>::operator VecX<T>() const {
    return VecX<T>(*this);
}

template <typename T>
VecX<T>::VecX(const VecX& o) {
    *this = o;
}

template <typename T>
VecX<T>::VecX(VecX&& o) noexcept : size_(o.size_), heap_cap_(o.heap_cap_), heap_(o.heap_) {
    if (size_ <= kSboCap) {
        for (int i = 0; i < size_; ++i) sbo_[i] = o.sbo_[i];
    }
    o.size_ = 0;
    o.heap_cap_ = 0;
    o.heap_ = nullptr;
}

template <typename T>
VecX<T>& VecX<T>::operator=(const VecX& o) {
    if (this == &o) return *this;
    resize(o.size_);
    const T* src = o.data();
    T* dst = data();
    for (int i = 0; i < size_; ++i) dst[i] = src[i];
    return *this;
}

template <typename T>
VecX<T>& VecX<T>::operator=(VecX&& o) noexcept {
    if (this == &o) return *this;
    delete[] heap_;
    size_ = o.size_;
    heap_cap_ = o.heap_cap_;
    heap_ = o.heap_;
    if (size_ <= kSboCap) {
        for (int i = 0; i < size_; ++i) sbo_[i] = o.sbo_[i];
    }
    o.size_ = 0;
    o.heap_cap_ = 0;
    o.heap_ = nullptr;
    return *this;
}

template <typename T>
VecX<T>::VecX(int n) {
    setZero(n);
}

template <typename T>
VecX<T>::VecX(const ConstVecSegment<T>& seg) {
    resize(seg.len_);
    T* dst = data();
    for (int i = 0; i < seg.len_; ++i) dst[i] = seg.ptr_[i];
}

template <typename T>
VecX<T>::VecX(const VecSegment<T>& seg) {
    resize(seg.len_);
    T* dst = data();
    for (int i = 0; i < seg.len_; ++i) dst[i] = seg.ptr_[i];
}

template <typename T>
VecX<T> VecX<T>::Zero(int n) {
    VecX v;
    v.setZero(n);
    return v;
}

template <typename T>
VecX<T> VecX<T>::Ones(int n) {
    VecX v;
    v.resize(n);
    detail::fill_val(v.data(), n, T(1));
    return v;
}

template <typename T>
void VecX<T>::resize(int n) {
    if (n > kSboCap && n > heap_cap_) {
        T* new_buf = new T[static_cast<std::size_t>(n)]();
        const int copy_n = size_ < n ? size_ : n;
        const T* old = data();
        for (int i = 0; i < copy_n; ++i) new_buf[i] = old[i];
        delete[] heap_;
        heap_ = new_buf;
        heap_cap_ = n;
    }
    size_ = n;
}

template <typename T>
void VecX<T>::setZero() {
    detail::fill_val(data(), size_, T(0));
}

template <typename T>
void VecX<T>::setZero(int n) {
    resize(n);
    setZero();
}

template <typename T>
T VecX<T>::norm() const {
    const T* p = data();
    T acc = T(0);
    for (int i = 0; i < size_; ++i) acc += p[i] * p[i];
    return detail::sqrt_val(acc);
}

template <typename T>
T VecX<T>::maxCoeff(Index* idx) const {
    const T* p = data();
    if (size_ <= 0) {
        if (idx) *idx = 0;
        return T(0);
    }
    Index best_i = 0;
    T best_v = p[0];
    for (int i = 1; i < size_; ++i) {
        if (p[i] > best_v) {
            best_v = p[i];
            best_i = i;
        }
    }
    if (idx) *idx = best_i;
    return best_v;
}

template <typename T>
T VecX<T>::minCoeff(Index* idx) const {
    const T* p = data();
    if (size_ <= 0) {
        if (idx) *idx = 0;
        return T(0);
    }
    Index best_i = 0;
    T best_v = p[0];
    for (int i = 1; i < size_; ++i) {
        if (p[i] < best_v) {
            best_v = p[i];
            best_i = i;
        }
    }
    if (idx) *idx = best_i;
    return best_v;
}

template <typename T>
VecX<T> VecX<T>::operator*(T s) const {
    VecX out;
    out.resize(size_);
    const T* src = data();
    T* dst = out.data();
    for (int i = 0; i < size_; ++i) dst[i] = src[i] * s;
    return out;
}

template <typename T>
VecX<T> VecX<T>::operator+(const VecX& o) const {
    VecX out;
    out.resize(size_);
    const T* a = data();
    const T* b = o.data();
    T* dst = out.data();
    for (int i = 0; i < size_; ++i) dst[i] = a[i] + b[i];
    return out;
}

template <typename T>
VecX<T> VecX<T>::operator-(const VecX& o) const {
    VecX out;
    out.resize(size_);
    const T* a = data();
    const T* b = o.data();
    T* dst = out.data();
    for (int i = 0; i < size_; ++i) dst[i] = a[i] - b[i];
    return out;
}

template <typename T>
VecX<T>& VecX<T>::operator*=(T s) {
    T* dst = data();
    for (int i = 0; i < size_; ++i) dst[i] *= s;
    return *this;
}

template <typename T>
VecX<T>& VecX<T>::operator+=(const VecX& o) {
    T* dst = data();
    const T* src = o.data();
    const int n = detail::min_int(size_, o.size_);
    for (int i = 0; i < n; ++i) dst[i] += src[i];
    return *this;
}

template <typename T>
VecX<T>& VecX<T>::operator-=(const VecX& o) {
    T* dst = data();
    const T* src = o.data();
    const int n = detail::min_int(size_, o.size_);
    for (int i = 0; i < n; ++i) dst[i] -= src[i];
    return *this;
}

template <typename T>
Mat3<T> Mat3<T>::inverse() const {
    const T a = m[0][0], b = m[0][1], c = m[0][2];
    const T d = m[1][0], e = m[1][1], f = m[1][2];
    const T g = m[2][0], h = m[2][1], i = m[2][2];

    const T c00 = e * i - f * h;
    const T c01 = -(d * i - f * g);
    const T c02 = d * h - e * g;
    const T c10 = -(b * i - c * h);
    const T c11 = a * i - c * g;
    const T c12 = -(a * h - b * g);
    const T c20 = b * f - c * e;
    const T c21 = -(a * f - c * d);
    const T c22 = a * e - b * d;

    const T det = a * c00 + b * c01 + c * c02;
    if (det == T(0)) return Zero();
    const T inv_det = T(1) / det;

    Mat3 out;
    out.m[0][0] = c00 * inv_det;
    out.m[0][1] = c10 * inv_det;
    out.m[0][2] = c20 * inv_det;
    out.m[1][0] = c01 * inv_det;
    out.m[1][1] = c11 * inv_det;
    out.m[1][2] = c21 * inv_det;
    out.m[2][0] = c02 * inv_det;
    out.m[2][1] = c12 * inv_det;
    out.m[2][2] = c22 * inv_det;
    return out;
}

template <typename T>
Mat3<T> Mat3<T>::operator*(const Mat3& o) const {
    Mat3 out;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            out.m[r][c] = m[r][0] * o.m[0][c] + m[r][1] * o.m[1][c] + m[r][2] * o.m[2][c];
        }
    }
    return out;
}

template <typename T>
MatColProxy<T>& MatColProxy<T>::operator=(const VecX<T>& v) {
    const int n = detail::min_int(mat_->rows_, v.size());
    const T* src = v.data();
    for (int r = 0; r < n; ++r) (*mat_)(r, col_) = src[r];
    return *this;
}

template <typename T>
MatRowProxy<T>& MatRowProxy<T>::operator=(const RowVecProxy<T>& v) {
    const int n = detail::min_int(mat_->cols_, v.size());
    for (int c = 0; c < n; ++c) (*mat_)(row_, c) = v(c);
    return *this;
}

template <typename T>
MatRowProxy<T>& MatRowProxy<T>::operator=(const VecX<T>& v) {
    const int n = detail::min_int(mat_->cols_, v.size());
    const T* src = v.data();
    for (int c = 0; c < n; ++c) (*mat_)(row_, c) = src[c];
    return *this;
}

template <typename T>
MatX<T>::MatX(const MatX& o) {
    *this = o;
}

template <typename T>
MatX<T>::MatX(MatX&& o) noexcept : rows_(o.rows_), cols_(o.cols_), heap_cap_(o.heap_cap_), heap_(o.heap_) {
    const int total = rows_ * cols_;
    if (total <= kSboCap) {
        for (int i = 0; i < total; ++i) sbo_[i] = o.sbo_[i];
    }
    o.rows_ = 0;
    o.cols_ = 0;
    o.heap_cap_ = 0;
    o.heap_ = nullptr;
}

template <typename T>
MatX<T>& MatX<T>::operator=(const MatX& o) {
    if (this == &o) return *this;
    resize(o.rows_, o.cols_);
    const int total = rows_ * cols_;
    const T* src = o.data();
    T* dst = data();
    for (int i = 0; i < total; ++i) dst[i] = src[i];
    return *this;
}

template <typename T>
MatX<T>& MatX<T>::operator=(MatX&& o) noexcept {
    if (this == &o) return *this;
    delete[] heap_;
    rows_ = o.rows_;
    cols_ = o.cols_;
    heap_cap_ = o.heap_cap_;
    heap_ = o.heap_;
    const int total = rows_ * cols_;
    if (total <= kSboCap) {
        for (int i = 0; i < total; ++i) sbo_[i] = o.sbo_[i];
    }
    o.rows_ = 0;
    o.cols_ = 0;
    o.heap_cap_ = 0;
    o.heap_ = nullptr;
    return *this;
}

template <typename T>
MatX<T>::MatX(int r, int c) {
    setZero(r, c);
}

template <typename T>
void MatX<T>::resize(int r, int c) {
    rows_ = r;
    cols_ = c;
    const int total = r * c;
    if (total > kSboCap && total > heap_cap_) {
        delete[] heap_;
        heap_ = new T[static_cast<std::size_t>(total)]();
        heap_cap_ = total;
    }
}

template <typename T>
void MatX<T>::setZero() {
    detail::fill_val(data(), rows_ * cols_, T(0));
}

template <typename T>
void MatX<T>::setZero(int r, int c) {
    resize(r, c);
    setZero();
}

// Single list used for both extern declarations (header) and definitions (s10_math.cpp).
// Keeping definitions inside s10_math.cpp avoids #pragma once skipping them under Unity builds.
#define S10_MATH_INSTANTIATIONS(MOD) \
    MOD VecX<float> Vec4<float>::replicate(int, int) const; \
    MOD void VecSegment<float>::setZero(); \
    MOD VecSegment<float>& VecSegment<float>::operator=(const VecSegment<float>&); \
    MOD Mat3<float> Mat3<float>::inverse() const; \
    MOD MatColProxy<float>& MatColProxy<float>::operator=(const VecX<float>&); \
    MOD MatRowProxy<float>& MatRowProxy<float>::operator=(const RowVecProxy<float>&); \
    MOD MatX<float>::MatX(int, int); \
    MOD MatX<float>::MatX(const MatX<float>&); \
    MOD MatX<float>& MatX<float>::operator=(const MatX<float>&); \
    MOD MatX<float>& MatX<float>::operator=(MatX<float>&&) noexcept; \
    MOD VecX<float>::VecX(int); \
    MOD VecX<float>::VecX(const VecX<float>&); \
    MOD VecX<float>::VecX(const VecSegment<float>&); \
    MOD VecX<float>& VecX<float>::operator=(const VecX<float>&); \
    MOD VecX<float>& VecX<float>::operator=(VecX<float>&&) noexcept; \
    MOD VecX<float> VecX<float>::Ones(int); \
    MOD VecX<float> VecX<float>::Zero(int); \
    MOD float VecX<float>::maxCoeff(std::ptrdiff_t*) const; \
    MOD float VecX<float>::minCoeff(std::ptrdiff_t*) const; \
    MOD VecX<float> VecX<float>::operator*(float) const; \
    MOD VecX<float>& VecX<float>::operator*=(float); \
    MOD VecX<float>& VecX<float>::operator+=(const VecX<float>&); \
    MOD VecX<float>& VecX<float>::operator-=(const VecX<float>&); \
    MOD void VecX<float>::setZero(int);

#if defined(S10_MATH_EXTERN_TEMPLATE) && !defined(S10_MATH_IMPLEMENTATION)
S10_MATH_INSTANTIATIONS(extern template)
#endif

using Vec3f = Vec3<float>;
using Vec3d = Vec3<double>;
using Vec4f = Vec4<float>;
using Vec4d = Vec4<double>;
using VecXf = VecX<float>;
using VecXd = VecX<double>;
using Mat3f = Mat3<float>;
using Mat3d = Mat3<double>;
using MatXf = MatX<float>;
using MatXd = MatX<double>;

static_assert(std::is_trivially_copyable_v<Vec3f>, "Vec3f must remain trivially copyable for MotionStateFeedback memset");
static_assert(std::is_trivially_copyable_v<Vec3d>, "Vec3d must remain trivially copyable");

}  // namespace s10_math
