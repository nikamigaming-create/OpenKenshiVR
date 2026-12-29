// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "okvr/math.hpp"

namespace okvr {
struct Float4 {
    float x, y, z, w;
};

// The shader's register(b0).
struct PanelConstants {
    Mat4 eyeVP[2], panel;
    Float4 cursor;     // position, style (see cursorStyle), held
    Float4 dimensions; // width and height in meters, then in pixels
    Float4 crop;       // origin and size within the image
    Float4 preview;    // edges of the marked drop in pixels
    Float4 mode;       // preview kind, textured goods, scene depth, baked finish
    Float4 tabs;       // hovered and open index tab, from one
    Float4 eye[2];     // position
    Mat4 back[2];      // clip to world
    Float4 arm[9];     // elbow, wrist and tip of three arms with their radii
    Float4 reach; // size of a pixel, whether arms alone cover the panel, whether the art is lit
    Float4 course; // start and end of the line on the relief map, in ink pixels
    Float4 compass; // heading in the dial's plane, map line kind
    Float4 motion;  // head forward and maximum peripheral opacity
};

constexpr char panelShader[] = R"(
cbuffer Panel:register(b0){row_major float4x4 eyeVP[2];row_major float4x4 panel;float4 cursor;float4 dimensions;float4 crop;float4 preview;float4 mode;float4 tabs;float4 eye[2];row_major float4x4 back[2];float4 arm[9];float4 reach;float4 course;float4 compass;float4 motion;};
struct V{float4 position:SV_POSITION;float2 uv:TEXCOORD;float4 material:COLOR;float2 itemUV:TEXCOORD2;};
struct G{float4 position:SV_POSITION;float2 uv:TEXCOORD;float4 material:COLOR;float3 local:TEXCOORD1;float2 itemUV:TEXCOORD2;uint layer:SV_RenderTargetArrayIndex;};
V gearVertex(float3 pos:POSITION,float2 uv:TEXCOORD,float4 col:COLOR,float2 itemUV:TEXCOORD2){
 V o;o.position=mul(panel,float4(pos*dimensions.xyx,1));o.uv=uv;o.material=col;o.itemUV=itemUV;return o;
}
V vertex(uint id:SV_VertexID){
 const float2 uv[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
 return gearVertex(float3(uv[id].x-.5,.5-uv[id].y,0),uv[id],0,0);
}
G projectEye(V v,uint index) {
 G o;o.position=mul(eyeVP[index],v.position);o.uv=v.uv;o.layer=index;
 o.material=v.material;o.itemUV=v.itemUV;o.local=v.position.xyz;return o;
}
G stereoGear(float3 pos:POSITION,float2 uv:TEXCOORD,float4 col:COLOR,float2 itemUV:TEXCOORD2,
             uint index:SV_InstanceID){
 return projectEye(gearVertex(pos,uv,col,itemUV),index);
}
G stereoPlane(uint id:SV_VertexID,uint index:SV_InstanceID){
 return projectEye(vertex(id),index);
}
[maxvertexcount(6)]void geometry(triangle V v[3],inout TriangleStream<G> stream){
 for(uint eye=0;eye<2;++eye){
  for(uint j=0;j<3;++j)stream.Append(projectEye(v[j],eye));
  stream.RestartStrip();
 }
}
Texture2D image:register(t0);Texture2D finish:register(t1);SamplerState linearClamp:register(s0);
Texture2DArray<float> scene:register(t2);
Texture2D bakeColour:register(t3);Texture2D bakeSurface:register(t4);
// Baked gear: warm key light, cool sky, ground bounce and a GGX highlight.
float3 lit(float3 albedo,float rough,float metal,float3 n,float3 v) {
 float3 l=normalize(float3(-.5,.8,.45)),h=normalize(l+v);
 float nl=saturate(dot(n,l)),nv=saturate(dot(n,v))+.0001,nh=saturate(dot(n,h)),vh=saturate(dot(v,h));
 float a=rough*rough,a2=a*a,d=nh*nh*(a2-1)+1;
 float k=(rough+1)*(rough+1)*.125;
 float3 f0=lerp(.04,albedo,metal),f=f0+(1-f0)*pow(1-vh,5);
 float3 spec=f*(a2/(3.14159*d*d))/(4*(nl*(1-k)+k)*(nv*(1-k)+k));
 float3 sky=lerp(float3(.30,.25,.20),float3(.50,.56,.66),n.y*.5+.5);
 float3 r=reflect(-v,n);
 float3 env=lerp(float3(.16,.13,.10),float3(.62,.66,.72),smoothstep(-.35,.75,r.y))*lerp(1,.45,rough);
 float3 fr=f0+(max(1-rough,f0)-f0)*pow(1-nv,5);
 return albedo*(1-metal)*(sky+nl*float3(1.05,.96,.82))+env*fr+min(spec,4)*nl*float3(1.05,.96,.82);
}
// Does this point of the world belong to the player's own arms?
bool limb(float2 xy,float depth,uint layer) {
 float2 ndc=float2(xy.x*reach.x*2-1,1-xy.y*reach.y*2);
 float4 at=mul(back[layer],float4(ndc,depth,1));
 float3 s=at.xyz/at.w;
 bool found=false;
 for(int i=0;i<3;++i)for(int j=0;j<2;++j) {
   float3 a=arm[i*3+j].xyz,b=arm[i*3+j+1].xyz-a;
   float t=saturate(dot(s-a,b)/max(dot(b,b),1e-6)),r=arm[i*3+j].w;
   float3 d=s-a-b*t;
   if(dot(d,d)<r*r)found=true;
 }
 return found;
}
// Tapered enamel needle on the outer ring of the food dial. Its heading
// changes with the same view that lights and positions the bracer.
float3 needle(float3 color,float2 xy) {
 float2 d=xy-float2(705,214);
 float along=dot(d,compass.xy), across=dot(d,float2(-compass.y,compass.x));
 float edge=max(abs(across)*1.6+along-166,94-along);
 float aa=max(1,fwidth(edge)*.5);
 float3 enamel=across>0?float3(.94,.29,.14):float3(1,.48,.22);
 float3 ink=lerp(color,float3(1,.85,.55),saturate(.5+(5-edge)/aa));
 return lerp(ink,enamel,saturate(.5-edge/aa));
}
// A dotted bearing between two points, not a pathfinding promise. Keep the
// endpoint on the land and the legend clear even when a pin is off the map.
float3 route(float3 color,float2 xy) {
 float2 path=course.zw-course.xy, to=xy-course.zw;
 float len=max(1,length(path));
 float along=dot(to,path)/len;
 float away=length(to-path*(along/len));
 float dash=abs(frac((along+16)/32)-.5)*32;
 float body=max(max(away-3,dash-10),max(along+30,34-len-along));
 float ring=abs(length(to)-28)-3.5;
 float dist=min(body,ring);
 float aa=max(1,max(fwidth(xy.x),fwidth(xy.y)));
 if(any(xy<float2(40,40)) || any(xy>=float2(1080,1080)))return color;
 float3 ink=compass.z==3?float3(.09,.29,.20):compass.z==2?float3(.10,.12,.14):float3(.62,.12,.05);
 float3 paper=lerp(color,float3(.94,.79,.53),.85*saturate(.5+(3-dist)/aa));
 return lerp(paper,ink,saturate(.5-dist/aa));
}
// Angular falloff around the same head-forward ray for both asymmetric eye
// projections. Leave the central 27 degrees and all subsequent gear clear.
float4 vignette(G p):SV_TARGET{
 float4 hit=mul(back[p.layer],float4(p.uv*float2(2,-2)+float2(-1,1),.5,1));
 float3 ray=normalize(hit.xyz-eye[p.layer].xyz*hit.w);
 float visible=smoothstep(.56,.891,dot(ray,motion.xyz));
 return float4(0,0,0,(1-visible)*motion.w);
}
void visibility(G p){
 // The stereo world and the gear share clip space. Let nearer fingers
 // and scenery occlude a physical object independently in each eye.
 if(mode.z>0) {
   float world=scene.Load(int4(p.position.xy,p.layer,0));
   if(world+.00008<p.position.z && (reach.z==0 || limb(p.position.xy,world,p.layer)))discard;
 }
}
float4 pixel(G p):SV_TARGET{
 visibility(p);
 float3 n=normalize(cross(ddy(p.local),ddx(p.local)));
 float3 sun=normalize(float3(-.5,.8,.45));
 float light=.69+.31*saturate(dot(n,sun))+.04*n.y;
 float sheen=pow(saturate(dot(n,normalize(sun+float3(0,0,1)))),18);
 int tag=(int)round(255*p.material.a);
 if(mode.w!=0 && tag>240 && tag<248) {
   float4 c=bakeColour.Sample(linearClamp,p.itemUV),b=bakeSurface.Sample(linearClamp,p.itemUV);
   float3 bn=b.xyz*2-1;
   bn=normalize(mul((float3x3)panel,bn));
   float3 v=normalize(eye[p.layer].xyz-p.local);
   // Thin straps are single sheets. Light the side that is seen.
   if(dot(bn,v)<-.3)bn=-bn;
   float3 albedo=pow(abs(c.rgb),2.2);
   int index=tag<247?tag-240:0;
   if(index>0 && index==(int)tabs.y)albedo*=1.55;
   if(index>0 && index==(int)tabs.x)albedo=lerp(albedo,float3(.88,.56,.20),.6);
   float3 shade=lit(albedo,c.a,b.a,bn,v);
   return float4(pow(shade/(1+.18*shade),1/2.2),1);
 }
 bool goods=tag>=248 && tag<=250;
 float4 color;
 if(tag>1){
   int tab=tag>240 && tag<247?tag-240:0;
   if(tab>0 && tab==(int)tabs.x)return float4(1,.84,.52,1);
   float2 grid=floor(p.uv*(goods?float2(1024,768):float2(175,85)));
   float speckle=frac(sin(dot(grid,float2(12.9898,78.233)))*43758.5453);
   float selected=tab>0 && tab==(int)tabs.y?.25:0;
   if(goods)light=.55+.52*saturate(dot(n,sun))+.12*n.y;
   color=float4(p.material.rgb*(light+selected+.16*(speckle-.5))+.026*sheen*p.material.r,1);
   if(tag==250 && mode.y>0) {
       float3 texel=finish.SampleGrad(linearClamp,frac(p.itemUV),ddx(p.itemUV),ddy(p.itemUV)).rgb;
       color.rgb=texel*(light+.24)+.03;
   }
   if(tag==249)color=image.Sample(linearClamp,p.itemUV);
   if(!goods)return color;
 } else {
   color=image.Sample(linearClamp,crop.xy+p.uv*crop.zw);
   if(any(compass.xy!=0))color.rgb=needle(color.rgb,p.uv*dimensions.zw);
   if(compass.z>0)color.rgb=route(color.rgb,p.uv*dimensions.zw);
 }
 if(mode.x>0) {
    float2 xy=p.uv*dimensions.zw;
    float2 d=min(xy-preview.xy,preview.zw-xy);
    float edge=min(d.x,d.y);
    float3 tint=mode.x==1?float3(1,.77,.35):mode.x==2?float3(.67,.74,.42):float3(1,.32,.16);
    if(edge>=0)color.rgb=lerp(color.rgb,tint,edge<6?.95:goods?.16:.28);
 }
 if(!goods && reach.w==0 && (cursor.z<0 || cursor.z>1)) {
   float metal=saturate((color.r-color.b)*2.2-.28);
   color.rgb=color.rgb*light+sheen*metal*float3(.035,.027,.019);
 }
 // A faint backing keeps sparse UI text readable over the moving world.
 float4 backing=float4(float3(.033,.024,.016)*.10,.10);color=color+backing*(1-color.a);
 if(cursor.z>0){float2 delta=(p.uv-cursor.xy)*dimensions.zw;float distance=length(delta);if(cursor.z>1 && distance<20)color=float4(.01,.01,.01,1);if(cursor.z>1?distance<15 && distance>8:distance<7 && distance>3)color=cursor.w>0?float4(1,.5,.2,1):float4(1,.87,.59,1);if(distance<2)color=float4(1,1,1,1);}
 return color;
})";
} // namespace okvr
