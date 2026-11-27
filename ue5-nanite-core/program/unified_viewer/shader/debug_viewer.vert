#version 450
#extension  GL_ARB_separate_shader_objects:enable
#extension GL_EXT_nonuniform_qualifier : enable

layout(location=0) out vec3 color;
layout(location=1) out vec3 coord;
layout(location=2) out float is_ext;
layout(location=3) out flat uint bvh_depth;
layout(location=4) out vec2 texcoord;
layout(location=5) out flat uint vs_view_mode;

layout(set=0,binding=0) buffer BindlessData{
    uint data[];
}data[];

layout(push_constant) uniform constant{
	uint swapchain_idx;
	uint num_swapchain_image;
}push_constants;

uint MurmurMix(uint Hash){
	Hash^=Hash>>16;
	Hash*=0x85ebca6b;
	Hash^=Hash>>13;
	Hash*=0xc2b2ae35;
	Hash^=Hash>>16;
	return Hash;
}

vec3 to_color(uint idx)
{
	uint Hash = MurmurMix(idx+1);

	vec3 color=vec3(
		(Hash>>0)&255,
		(Hash>>8)&255,
		(Hash>>16)&255
	);

	return color*(1.0f/255.0f);
}

// CPUBVH9 25-color heatmap palette (purple->blue->cyan->green->yellow->orange)
// Cold=deep BVH level(blue), Hot=shallow BVH level(red/yellow)
vec3 heatmap_color(float t) {
	t = clamp(t, 0.0, 0.999);
	float idx_float = t * 24.0;
	int idx = int(floor(idx_float));
	float frac = idx_float - float(idx);

	// 25-color palette matching CPUBVH9 RGB::GenerateHeatmapRGB
	vec3 pal[25] = {
		vec3( 68,   1,  84) / 255.0,
		vec3( 71,  17, 100) / 255.0,
		vec3( 72,  31, 112) / 255.0,
		vec3( 71,  45, 123) / 255.0,
		vec3( 68,  58, 131) / 255.0,
		vec3( 64,  70, 136) / 255.0,
		vec3( 59,  82, 139) / 255.0,
		vec3( 54,  93, 141) / 255.0,
		vec3( 49, 104, 142) / 255.0,
		vec3( 44, 114, 142) / 255.0,
		vec3( 40, 124, 142) / 255.0,
		vec3( 36, 134, 142) / 255.0,
		vec3( 33, 144, 140) / 255.0,
		vec3( 31, 154, 138) / 255.0,
		vec3( 32, 164, 134) / 255.0,
		vec3( 39, 173, 129) / 255.0,
		vec3( 53, 183, 121) / 255.0,
		vec3( 71, 193, 110) / 255.0,
		vec3( 93, 200,  99) / 255.0,
		vec3(117, 208,  84) / 255.0,
		vec3(143, 215,  68) / 255.0,
		vec3(170, 220,  50) / 255.0,
		vec3(199, 224,  32) / 255.0,
		vec3(227, 228,  24) / 255.0,
		vec3(253, 231,  37) / 255.0,
	};
	return mix(pal[idx], pal[idx + 1], frac);
}

uint cycle3(uint i){
    uint imod3=i%3;
    return i-imod3+((1<<imod3)&3);
}
uint cycle3(uint i,uint ofs){
    return i-i%3+(i+ofs)%3;
}

struct FrameContext{
	mat4 vp_mat;
    uint view_mode;// 0:tri 1:cluster 2:group 3:sphere 4:bvh_depth 5:bounds_test 6:tri_test
    uint level;
	uint display_ext_edge;
	uint bvh_max_depth;
	uint bvh_max_bounds_test;
	uint bvh_max_tri_test;
	uint compute_uv;
};

FrameContext get_frame_context(){
	uint idx=push_constants.swapchain_idx;
	FrameContext context;
	for(int i=0;i<4;i++){
		vec4 p;
		p.x=uintBitsToFloat(data[idx].data[i*4]);
		p.y=uintBitsToFloat(data[idx].data[i*4+1]);
		p.z=uintBitsToFloat(data[idx].data[i*4+2]);
		p.w=uintBitsToFloat(data[idx].data[i*4+3]);
		context.vp_mat[i]=p;
	}
	context.view_mode=data[idx].data[16];
	context.level=data[idx].data[17];
	context.display_ext_edge=data[idx].data[18];
	context.bvh_max_depth=data[idx].data[19];
	context.bvh_max_bounds_test=data[idx].data[20];
	context.bvh_max_tri_test=data[idx].data[21];
	context.compute_uv=data[idx].data[22];
	return context;
}

struct Cluster{
	uint num_tri;
	uint idx_ofs;
	uint num_vert;
	uint pos_ofs;

	vec4 bounds;
	uint group_id;
	uint mip_level;
	uint bounds_test_count;
	uint tri_test_count;

	//de
	uint cluster_id;
	uint buffer_idx;
	uint flag_ofs;
};

uint cluster_buffer_offset(){
	return push_constants.num_swapchain_image;
}

Cluster get_cluster(uint cluster_id){
	Cluster cluster;
	uint idx=cluster_id+cluster_buffer_offset();

	cluster.num_tri=data[nonuniformEXT(idx)].data[0];
	cluster.num_vert=data[nonuniformEXT(idx)].data[1];
	cluster.group_id=data[nonuniformEXT(idx)].data[2];
	cluster.mip_level=data[nonuniformEXT(idx)].data[3];
	bvh_depth=data[nonuniformEXT(idx)].data[4];
	cluster.bounds_test_count=data[nonuniformEXT(idx)].data[5];
	cluster.tri_test_count=data[nonuniformEXT(idx)].data[6];

	cluster.bounds.x=uintBitsToFloat(data[nonuniformEXT(idx)].data[7]);
	cluster.bounds.y=uintBitsToFloat(data[nonuniformEXT(idx)].data[8]);
	cluster.bounds.z=uintBitsToFloat(data[nonuniformEXT(idx)].data[9]);
	cluster.bounds.w=uintBitsToFloat(data[nonuniformEXT(idx)].data[10]);

	cluster.idx_ofs=11;
	cluster.pos_ofs=11+cluster.num_tri;

	//de
	cluster.cluster_id=cluster_id;
	cluster.buffer_idx=idx;
	cluster.flag_ofs=11+cluster.num_tri+cluster.num_vert*5;
	return cluster;
}

vec3 get_position(Cluster cluster,uint index){
	uint tri_id=index/3;
	uint packed_tri=data[nonuniformEXT(cluster.buffer_idx)].data[tri_id+cluster.idx_ofs];
	uint v_idx=((packed_tri>>(index%3*8))&255);

	vec3 p;
    p.x=uintBitsToFloat(data[nonuniformEXT(cluster.buffer_idx)].data[v_idx*5+cluster.pos_ofs]);
    p.y=uintBitsToFloat(data[nonuniformEXT(cluster.buffer_idx)].data[v_idx*5+1+cluster.pos_ofs]);
    p.z=uintBitsToFloat(data[nonuniformEXT(cluster.buffer_idx)].data[v_idx*5+2+cluster.pos_ofs]);
	return p;
}

vec2 get_tex_coords(Cluster cluster,uint index){
	uint tri_id=index/3;
	uint packed_tri=data[nonuniformEXT(cluster.buffer_idx)].data[tri_id+cluster.idx_ofs];
	uint v_idx=((packed_tri>>(index%3*8))&255);

	vec2 c;
    c.x=uintBitsToFloat(data[nonuniformEXT(cluster.buffer_idx)].data[v_idx*5+3+cluster.pos_ofs]);
    c.y=uintBitsToFloat(data[nonuniformEXT(cluster.buffer_idx)].data[v_idx*5+4+cluster.pos_ofs]);
	return c;
}

#define pi 3.1415926535

void main(){
	uint cluster_id=gl_InstanceIndex;
	uint index_id=gl_VertexIndex;
	uint tri_id=index_id/3;

	FrameContext context=get_frame_context();
	Cluster cluster=get_cluster(cluster_id);

	if(tri_id>=cluster.num_tri||cluster.mip_level!=context.level){
		gl_Position=vec4(0.0/0.0);
		return;
	}

		vec3 p;
		if(context.view_mode==3){
			if(tri_id>=64){
				gl_Position=vec4(0.0/0.0);
				return;
			}
			uint t=tri_id/2;
			uint x=t>>2;
			uint y=t&3;
			uint i=index_id%6;
			if(i>=3) i-=2;
			else i=index_id%6;
			x+=(i&1);
			y+=(i>>1);
			vec3 tp;
			float theta=y*pi*0.25;
			float phi=x*pi*0.25;
			tp.x=sin(theta)*cos(phi);
			tp.y=sin(theta)*sin(phi);
			tp.z=cos(theta);

			p=cluster.bounds.xyz+tp*cluster.bounds.w;
			context.display_ext_edge=0;
			texcoord=vec2(0);
		}
		else{
			p=get_position(cluster,index_id);
			texcoord=get_tex_coords(cluster,index_id);
		}

		if(context.compute_uv!=0){
			vec3 dir=normalize(p);
			texcoord=vec2(
				0.5+atan(dir.z,dir.x)/(2.0*pi),
				0.5-asin(clamp(dir.y,-1.0,1.0))/pi
			);
		}

		if(context.view_mode==0) color=to_color(tri_id);
		else if(context.view_mode==1) color=to_color(cluster_id);
		else if(context.view_mode==2) color=to_color(cluster.group_id);
		else if(context.view_mode==3) color=to_color(cluster_id);
		else if(context.view_mode==4){
			float t = float(bvh_depth) / max(1.0, float(context.bvh_max_depth));
			color=heatmap_color(t);
		}
		else if(context.view_mode==5){
			float t = float(cluster.bounds_test_count) / max(1.0, float(context.bvh_max_bounds_test));
			color=heatmap_color(t);
		}
		else if(context.view_mode==6){
			float t = float(cluster.tri_test_count) / max(1.0, float(context.bvh_max_tri_test));
			color=heatmap_color(t);
		}
		else if(context.view_mode==7){
			color=vec3(1);
		}
		else color=to_color(tri_id);

		vs_view_mode=context.view_mode;

		if(context.display_ext_edge!=0){
			uint t=data[nonuniformEXT(cluster.buffer_idx)].data[index_id+cluster.flag_ofs];
			t|=data[nonuniformEXT(cluster.buffer_idx)].data[cycle3(index_id,2)+cluster.flag_ofs];
			is_ext=t;

			vec3 tc=vec3(0);
			tc[index_id%3]=1;
			coord=tc;
		}
		else{
			is_ext=0;
			coord=vec3(0);
		}

		gl_Position=context.vp_mat*vec4(p,1);

}