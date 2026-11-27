#version 450
#extension  GL_ARB_separate_shader_objects:enable
#extension GL_EXT_nonuniform_qualifier : enable

layout(location=0) in vec3 color;
layout(location=1) in vec3 coord;
layout(location=2) in float is_ext;
layout(location=4) in vec2 texcoord;
layout(location=5) in flat uint vs_view_mode;

layout(set=1, binding=0) uniform sampler2D textures[];

layout(location=0) out vec4 out_color;

void main(){
    float t=1-min(min(coord.x,coord.y),coord.z);
    t=min(t,is_ext);
    t=clamp(pow(t+0.1,50)+0.2,0,1);

    vec3 c=mix(color,vec3(1),t);

    // Only sample texture in texture mode (view_mode 7)
    if(vs_view_mode==7u){
        vec4 tex_color = texture(textures[nonuniformEXT(0)], texcoord);
        c = tex_color.rgb;
    }

    out_color=vec4(c,1);
}
