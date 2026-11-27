#pragma once

#include "../Ue5NaniteExport.h"
#include "../util/vec_types.h"
#include <cmath> 
#include <algorithm>
#include "../util/vec_math.h"
struct Ray {
   vec3 origin;
   vec3 direction;
   vec3 inv_direction;

   Ray(const vec3& o, const vec3& d)
       : origin(o), direction(d), inv_direction({1.0f / d.x, 1.0f / d.y, 1.0f / d.z}) {
   }
};

struct UE5_NANITE_API Bounds{
    vec3 pmin,pmax;
    Bounds(){pmin={1e9,1e9,1e9},pmax={-1e9,-1e9,-1e9};}
    Bounds(vec3 p){pmin=p,pmax=p;}
    Bounds(const vec3& min, const vec3& max) : pmin(min), pmax(max) {}

    void expand(const vec3& pos) {
        pmin.x = std::min(pmin.x, pos.x);
        pmin.y = std::min(pmin.y, pos.y);
        pmin.z = std::min(pmin.z, pos.z);

        pmax.x = std::max(pmax.x, pos.x);
        pmax.y = std::max(pmax.y, pos.y);
        pmax.z = std::max(pmax.z, pos.z);
    }

    void expand(const Bounds& bounds) {
        expand(bounds.pmin);
        expand(bounds.pmax);
    }

    bool contains(const vec3& pos) const {
        return pos.x >= pmin.x && pos.x <= pmax.x &&
            pos.y >= pmin.y && pos.y <= pmax.y &&
            pos.z >= pmin.z && pos.z <= pmax.z;
    }

    vec3 diagonal() const {
        return pmax - pmin;
    }

    vec3 center() const {
        return (pmin + pmax) * 0.5f;
    }

    f32 area() const {
        vec3 d = diagonal();
        return (d.x * (d.y + d.z) + d.y * d.z) * 2.0f;
    }

    f32 volume() const {
        vec3 d = diagonal();
        return d.x * d.y * d.z;
    }

    Bounds operator+(const Bounds& b) const {
        Bounds result;
        result.pmin.x = std::min(pmin.x, b.pmin.x);
        result.pmin.y = std::min(pmin.y, b.pmin.y);
        result.pmin.z = std::min(pmin.z, b.pmin.z);

        result.pmax.x = std::max(pmax.x, b.pmax.x);
        result.pmax.y = std::max(pmax.y, b.pmax.y);
        result.pmax.z = std::max(pmax.z, b.pmax.z);
        return result;
    }

    Bounds operator+(const vec3& b) const {
        Bounds result;
        result.pmin.x = std::min(pmin.x, b.x);
        result.pmin.y = std::min(pmin.y, b.y);
        result.pmin.z = std::min(pmin.z, b.z);

        result.pmax.x = std::max(pmax.x, b.x);
        result.pmax.y = std::max(pmax.y, b.y);
        result.pmax.z = std::max(pmax.z, b.z);
        return result;
    }

    // �����ཻ����
    bool intersect(const Ray& ray, f32 t_min, f32 t_max) const;
    bool intersect(const Ray& ray, const vec3& inv_dir, f32 t_min, f32 t_max) const;
};

struct UE5_NANITE_API Sphere{
    vec3 center;
    f32 radius;

    Sphere() : center(0.0f), radius(0.0f) {}
    Sphere(const vec3& c, f32 r) : center(c), radius(r) {}

    Sphere operator+(Sphere b);
    static Sphere from_points(vec3* pos,u32 size);
    static Sphere from_spheres(Sphere* spheres,u32 size);

    bool contains(const vec3& pos) const {
        vec3 d = pos - center;
        return dot(d, d) <= radius * radius;
    }

    bool intersect(const Ray& ray, f32& t) const {
        vec3 oc = ray.origin - center;
        f32 a = dot(ray.direction, ray.direction);
        f32 b = 2.0f * dot(oc, ray.direction);
        f32 c = dot(oc, oc) - radius * radius;
        f32 discriminant = b * b - 4.0f * a * c;

        if (discriminant < 0) return false;

        f32 sqrt_disc = sqrt(discriminant);
        f32 t0 = (-b - sqrt_disc) / (2.0f * a);
        f32 t1 = (-b + sqrt_disc) / (2.0f * a);

        t = t0;
        if (t0 < 0) t = t1;
        if (t < 0) return false;

        return true;
    }

};