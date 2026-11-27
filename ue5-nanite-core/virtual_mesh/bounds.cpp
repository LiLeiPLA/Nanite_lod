#pragma once

#include "bounds.h"
#include <algorithm>
#include "../util/vec_math.h"
#include <assert.h>

bool Bounds::intersect(const Ray& ray, f32 t_min, f32 t_max) const {
    return intersect(ray, ray.inv_direction, t_min, t_max);
}

bool Bounds::intersect(const Ray& ray, const vec3& inv_dir, f32 t_min, f32 t_max) const {
    // ʹ��slab����
    f32 tx1 = (pmin.x - ray.origin.x) * inv_dir.x;
    f32 tx2 = (pmax.x - ray.origin.x) * inv_dir.x;

    f32 tmin = std::min(tx1, tx2);
    f32 tmax = std::max(tx1, tx2);

    f32 ty1 = (pmin.y - ray.origin.y) * inv_dir.y;
    f32 ty2 = (pmax.y - ray.origin.y) * inv_dir.y;

    tmin = std::max(tmin, std::min(ty1, ty2));
    tmax = std::min(tmax, std::max(ty1, ty2));

    f32 tz1 = (pmin.z - ray.origin.z) * inv_dir.z;
    f32 tz2 = (pmax.z - ray.origin.z) * inv_dir.z;

    tmin = std::max(tmin, std::min(tz1, tz2));
    tmax = std::min(tmax, std::max(tz1, tz2));

    return tmax >= std::max(tmin, t_min) && tmin <= t_max;
}

Sphere Sphere::from_points(vec3* pos,u32 size){
    u32 min_idx[3]={};
    u32 max_idx[3]={};
    for(u32 i=0;i<size;i++){
        for(int k=0;k<3;k++){
            if(pos[i][k]<pos[min_idx[k]][k]) min_idx[k]=i;
            if(pos[i][k]>pos[max_idx[k]][k]) max_idx[k]=i;
        }
    }
    f32 max_len=0;
    u32 max_axis=0;
    for(u32 k=0;k<3;k++){
        vec3 pmin=pos[min_idx[k]];
        vec3 pmax=pos[max_idx[k]];
        f32 tlen=length2(pmax-pmin);
        if(tlen>max_len) max_len=tlen,max_axis=k;
    }
    vec3 pmin=pos[min_idx[max_axis]];
    vec3 pmax=pos[max_idx[max_axis]];

    Sphere sphere;
    sphere.center=(pmin+pmax)*0.5f;
    sphere.radius=f32(0.5*sqrt(max_len));
    max_len=sphere.radius*sphere.radius;

    for(u32 i=0;i<size;i++){
        f32 len=length2(pos[i]-sphere.center);
        if(len>max_len){
            len=sqrt(len);
            f32 t=0.5-0.5*(sphere.radius/len);
            sphere.center=sphere.center+(pos[i]-sphere.center)*t;
            sphere.radius=(sphere.radius+len)*0.5;
            max_len=sphere.radius*sphere.radius;
        }
    }
    //
    for(u32 i=0;i<size;i++){
        f32 len=length(pos[i]-sphere.center);
        //assert(len-1e-6<=sphere.radius);
    }
    return sphere;
}

inline f32 sqr(f32 x){return x*x;}

Sphere Sphere::operator+(Sphere b){
    vec3 t=b.center-center;
    f32 tlen2=length2(t);
    if(sqr(radius-b.radius)>=tlen2){
        return radius<b.radius?b:*this;
    }
    Sphere sphere;
    f32 tlen=sqrt(tlen2);
    sphere.radius=(tlen+radius+b.radius)*0.5;
    sphere.center=center+t*((sphere.radius-radius)/tlen);
    return sphere;
}

Sphere Sphere::from_spheres(Sphere* spheres,u32 size){
    u32 min_idx[3]={};
    u32 max_idx[3]={};
    for(u32 i=0;i<size;i++){
        for(u32 k=0;k<3;k++){
            if(spheres[i].center[k]-spheres[i].radius < spheres[min_idx[k]].center[k]-spheres[min_idx[k]].radius)
                min_idx[k]=i;
            if(spheres[i].center[k]+spheres[i].radius < spheres[max_idx[k]].center[k]+spheres[max_idx[k]].radius)
                max_idx[k]=i;
        }
    }
    f32 max_len=0;
    u32 max_axis=0;
    for(u32 k=0;k<3;k++){
        Sphere spmin=spheres[min_idx[k]];
        Sphere spmax=spheres[max_idx[k]];
        f32 tlen=length(spmax.center-spmin.center)+spmax.radius+spmin.radius;
        if(tlen>max_len) max_len=tlen,max_axis=k;
    }
    Sphere sphere=spheres[min_idx[max_axis]];
    sphere=sphere+spheres[max_idx[max_axis]];
    for(u32 i=0;i<size;i++){
        sphere=sphere+spheres[i];
    }
    //
    for(u32 i=0;i<size;i++){
        f32 t1=sqr(sphere.radius-spheres[i].radius);
        f32 t2=length2(sphere.center-spheres[i].center);
        //assert(t1+1e-6>=t2);
    }
    return sphere;
}