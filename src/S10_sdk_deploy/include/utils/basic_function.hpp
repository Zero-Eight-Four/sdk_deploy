/**
 * @file basic_function.hpp
 * @brief basic function
 * @author DeepRobotics
 * @version 1.0
 * @date 2025-11-07
 * 
 * @copyright Copyright (c) 2025  DeepRobotics
 * 
 */
#pragma once
#include "common_types.h"
#include "custom_types.h"
#include <cstdio>
#include <ctime>

using namespace types;

inline float Deg2Rad(float deg){
    return deg /180.f * M_PI;
}

inline float Rad2Deg(float rad){
    return rad / M_PI * 180.;
}

inline float LimitNumber(float data, float limit){
#if defined(__GNUC__) || defined(__clang__)
    limit = __builtin_fabsf(limit);
#else
    limit = fabs(limit);
#endif
    if(data > limit) data = limit;
    else if(data < -limit) data = -limit;
    return data;
}

inline float LimitNumber(float data, float low, float high){
    if(low > high){
        std::fprintf(stderr, "error limit range\n");
        return data;
    }
    if(data > high) return high;
    if(data < low) return low;
    return data;
}

inline Mat3f RpyToRm(const Vec3f &rpy){
#if defined(__GNUC__) || defined(__clang__)
    const float cr = __builtin_cosf(rpy(0)), sr = __builtin_sinf(rpy(0));
    const float cp = __builtin_cosf(rpy(1)), sp = __builtin_sinf(rpy(1));
    const float cy = __builtin_cosf(rpy(2)), sy = __builtin_sinf(rpy(2));
#else
    const float cr = std::cos(rpy(0)), sr = std::sin(rpy(0));
    const float cp = std::cos(rpy(1)), sp = std::sin(rpy(1));
    const float cy = std::cos(rpy(2)), sy = std::sin(rpy(2));
#endif
    Mat3f rm;
    rm(0, 0) = cy * cp;
    rm(0, 1) = cy * sp * sr - sy * cr;
    rm(0, 2) = cy * sp * cr + sy * sr;
    rm(1, 0) = sy * cp;
    rm(1, 1) = sy * sp * sr + cy * cr;
    rm(1, 2) = sy * sp * cr - cy * sr;
    rm(2, 0) = -sp;
    rm(2, 1) = cp * sr;
    rm(2, 2) = cp * cr;
    return rm;
}

inline float NormalizeAngle(float angle) {
#if defined(__GNUC__) || defined(__clang__)
    float result = static_cast<float>(__builtin_fmod(static_cast<double>(angle), 2 * M_PI));
#else
    float result = std::fmod(angle, 2 * M_PI);
#endif
    if (result < 0) {
        result += 2 * M_PI;
    }
    if (result > M_PI) {
        result -= 2 * M_PI;
    }
    return result;
}

inline float Sign(const float &i){
    if (i > 0) {
        return 1.;
    } else if (i == 0) {
        return 0.;
    } else {
        return -1.;
    }
}

inline  double GetTimestampMs(){
    static timespec startup_timestamp;
    timespec now_timestamp;
    if (startup_timestamp.tv_sec + startup_timestamp.tv_nsec == 0) {
        clock_gettime(CLOCK_MONOTONIC,&startup_timestamp);
    }
    clock_gettime(CLOCK_MONOTONIC,&now_timestamp);
    return (now_timestamp.tv_sec-startup_timestamp.tv_sec)*1e3 + (now_timestamp.tv_nsec-startup_timestamp.tv_nsec)/1e6;
}

inline float GetCubicSplinePos(float x0, float v0, float xf, float vf, float t, float T){
        if(t >= T) return xf;
        float a, b, c, d;
        d = x0;
        c = v0;
        const double Td = T;
        const double td = t;
        a = static_cast<float>((vf * Td - 2.0 * xf + v0 * Td + 2.0 * x0) / (Td * Td * Td));
        b = static_cast<float>((3.0 * xf - vf * Td - 2.0 * v0 * Td - 3.0 * x0) / (Td * Td));
        return static_cast<float>(a * (td * td * td) + b * (td * td) + c * td + d);
}

inline float GetCubicSplineVel(float x0, float v0, float xf, float vf, float t, float T){
    if(t >= T) return 0;
    float a, b, c;
    c = v0;
    const double Td = T;
    const double td = t;
    a = static_cast<float>((vf * Td - 2.0 * xf + v0 * Td + 2.0 * x0) / (Td * Td * Td));
    b = static_cast<float>((3.0 * xf - vf * Td - 2.0 * v0 * Td - 3.0 * x0) / (Td * Td));
    return static_cast<float>(3.0 * a * (td * td) + 2.0 * b * td + c);
}
