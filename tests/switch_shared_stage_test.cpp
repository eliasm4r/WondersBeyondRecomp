// The renderer's own shader code on the Switch's Mesa version (20.1.0-rc3, software rasteriser): every pixel shader of a
// played session, built with its own vertex shader and with the shared vertex program, has to draw the same picture.
#include "gpu/gx_render_gl.cpp"
#include <cassert>
#include <fstream>
#include <random>
#include <sstream>
#include <set>
using namespace wp::gx::render;
#define S(x) std::string(reinterpret_cast<const char*>(x))
static double now(){ return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int c,char**v){
  auto gpd=reinterpret_cast<EGLDisplay(*)(EGLenum,void*,const EGLint*)>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
  EGLDisplay d=gpd(0x31DD,nullptr,nullptr); EGLint a,b; assert(eglInitialize(d,&a,&b)); assert(eglBindAPI(EGL_OPENGL_ES_API));
  EGLint ca[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_NONE}; EGLConfig cf; EGLint n=0; assert(eglChooseConfig(d,ca,&cf,1,&n)&&n);
  EGLint at[]={EGL_CONTEXT_MAJOR_VERSION,3,EGL_CONTEXT_MINOR_VERSION,2,EGL_NONE}; EGLContext x=eglCreateContext(d,cf,EGL_NO_CONTEXT,at); assert(x!=EGL_NO_CONTEXT); assert(eglMakeCurrent(d,EGL_NO_SURFACE,EGL_NO_SURFACE,x));
  assert(load_functions()); std::printf("%s | %s\n",S(gl.GetString(GL_RENDERER)).c_str(),S(gl.GetString(GL_VERSION)).c_str());
  double t=now(); assert(create_pipeline()); std::printf("base programs %.0f ms, stages separate: %d\n",now()-t,g_stages.separate);
  t=now(); bool run=create_run_pipeline(); std::printf("run pipeline %d, %.0f ms, separate %d\n",run,now()-t,g_stages.separate); assert(run&&g_stages.separate);
  assert(gl.GetError()==0);
  std::vector<std::string> keys; std::ifstream f(v[1]); std::string line; while(std::getline(f,line)){ auto p=line.find("variant kind=1 key="); if(p==std::string::npos) continue; std::istringstream w(line.substr(p+19)); std::string k; uint32_t u; while(w>>std::hex>>u) k.append(reinterpret_cast<char*>(&u),4); keys.push_back(k); }
  std::printf("%zu pixel shaders\n",keys.size());
  Target rt; assert(create_render_texture(rt,96,96)); gl.Viewport(0,0,96,96);
  std::mt19937 r(7); auto rf=[&](float lo,float hi){ return lo+(hi-lo)*(r()%10000)/10000.0f; };
  for(int i=0;i<8;i++){ GLuint tx; std::vector<uint32_t> px(16*16); for(auto&p:px) p=r(); gl.ActiveTexture(GL_TEXTURE0+i); gl.GenTextures(1,&tx); gl.BindTexture(GL_TEXTURE_2D,tx); gl.TexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,16,16,0,GL_RGBA,GL_UNSIGNED_BYTE,px.data()); gl.TexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST); }
  // One run: identity position matrix, a plain projection, eight texture coordinates from the eight inputs.
  std::vector<float> rows(1024*4,0.0f); auto put=[&](int row,float a0,float a1,float a2,float a3){ float q[4]={a0,a1,a2,a3}; std::memcpy(&rows[row*4],q,16); };
  const int origin=200; 
  for(int m=0;m<64;m++) put(origin+m,m%3==0,m%3==1,m%3==2,0.0f);
  put(0,1,0,1,0); put(1,1,0,1,0); put(2,1,0,1,0); put(3,16777215,16777215,200,8);
  for(int k=0;k<8;k++){ put(7+7*k,5+k,0,0,0); }
  std::vector<std::vector<float>> verts; struct V{ float p[3]; uint8_t c0[4],c1[4]; float t[8][2]; }; std::vector<V> vs(90); for(auto&q:vs){ q.p[0]=rf(-1,1);q.p[1]=rf(-1,1);q.p[2]=rf(0.1f,0.9f); for(int i=0;i<4;i++){q.c0[i]=r();q.c1[i]=r();} for(auto&u:q.t){u[0]=rf(-1,2);u[1]=rf(-1,2);} }
  GLuint vao,vbo,ubo; gl.GenVertexArrays(1,&vao); gl.BindVertexArray(vao); gl.GenBuffers(1,&vbo); gl.BindBuffer(GL_ARRAY_BUFFER,vbo); gl.BufferData(GL_ARRAY_BUFFER,vs.size()*sizeof(V),vs.data(),GL_STATIC_DRAW);
  gl.EnableVertexAttribArray(0); gl.VertexAttribPointer(0,3,GL_FLOAT,0,sizeof(V),(void*)0); gl.EnableVertexAttribArray(1); gl.VertexAttribPointer(1,4,GL_UNSIGNED_BYTE,1,sizeof(V),(void*)12); gl.EnableVertexAttribArray(2); gl.VertexAttribPointer(2,4,GL_UNSIGNED_BYTE,1,sizeof(V),(void*)16);
  gl.VertexAttrib4f(3,0,0,1,0); for(int i=4;i<7;i++) gl.VertexAttribI4ui(i,0,0,0,0); for(int i=0;i<8;i++){ gl.EnableVertexAttribArray(7+i); gl.VertexAttribPointer(7+i,2,GL_FLOAT,0,sizeof(V),(void*)(size_t)(20+8*i)); }
  gl.GenBuffers(1,&ubo); gl.ActiveTexture(GL_TEXTURE0+kRowsUnit); GLuint rb,rtx; gl.GenBuffers(1,&rb); gl.BindBuffer(GL_TEXTURE_BUFFER,rb); gl.BufferData(GL_TEXTURE_BUFFER,rows.size()*4,rows.data(),GL_STATIC_DRAW); gl.GenTextures(1,&rtx); gl.BindTexture(GL_TEXTURE_BUFFER,rtx); gl.TexBuffer(GL_TEXTURE_BUFFER,GL_RGBA32F,rb); assert(gl.GetError()==0);
  double ms[2]={}; int same=0,drawn=0,differ=0,blank=0; auto picture=[&](const Program& p){ gl.BindVertexArray(vao); use_program(p); gl.Uniform1i(p.row,0); gl.ClearColor(0.2f,0.4f,0.6f,0.8f); gl.Clear(GL_COLOR_BUFFER_BIT); gl.DrawArrays(GL_TRIANGLES,0,(int)vs.size()); GLenum e=gl.GetError(); if(e) std::printf("GL error 0x%x\n",e); std::vector<uint32_t> out(96*96); gl.ReadPixels(0,0,96,96,GL_RGBA,GL_UNSIGNED_BYTE,out.data()); return out; };
  std::vector<Program> kept; std::vector<std::vector<uint32_t>> first; std::vector<Constants> cs;
  for(auto&k:keys){ const uint32_t* w=reinterpret_cast<const uint32_t*>(k.data()); Constants q{}; std::memset(&q,0,sizeof q); for(auto&m:q.initial) for(float&z:m) z=(float)(r()%256); for(auto&m:q.konst) for(float&z:m) z=(float)(r()%256); for(auto&m:q.texdims){ m[0]=m[1]=16; m[2]=m[3]=1; } q.header[0]=w[0]; std::memcpy(q.swaps,w+2,16); std::memcpy(q.indirect,w+6,16); for(uint32_t i=0;i<w[0]&&i<16;i++){ std::memcpy(q.stage[i],w+10+i*5,16); q.tevind[i][0]=w[14+i*5]; } cs.push_back(q);
    gl.BindBuffer(GL_UNIFORM_BUFFER,ubo); gl.BufferData(GL_UNIFORM_BUFFER,sizeof q,&q,GL_STREAM_DRAW); gl.BindBufferBase(GL_UNIFORM_BUFFER,0,ubo);
    std::vector<uint32_t> img[2]; for(int s=0;s<2;s++){ g_stages.separate=s==1; Variant var; double t0=now(); start_variant(var,1,k); finish_variant(var,1,k,false); ms[s]+=now()-t0; assert(var.program.id&&(var.program.pipeline!=0)==(s==1)); img[s]=picture(var.program); if(s){ kept.push_back(var.program); first.push_back(img[1]); } }
    int px=0; uint32_t bg=img[0][0]; std::set<uint32_t> colors(img[0].begin(),img[0].end()); (void)bg; px=colors.size(); if(px<8) blank++; else drawn++; if(img[0]==img[1]) same++; else { differ++; int m=0; for(size_t i=0;i<img[0].size();i++) m+=img[0][i]!=img[1][i]; std::printf("differs: %d pixels\n",m); } }
  std::printf("%d the same, %d different; %d with a real picture, %d plain\nwhole programs %.1f ms each, shared vertex program %.1f ms each\n",same,differ,drawn,blank,ms[0]/keys.size(),ms[1]/keys.size());
  // Switching between them again, mixed with whole programs in between.
  int bad=0; for(int i=0;i<600;i++){ size_t j=r()%kept.size(); gl.BufferData(GL_UNIFORM_BUFFER,sizeof(Constants),&cs[j],GL_STREAM_DRAW); if(i%3==0){ use_fullscreen(g_device.present,1.0f); gl.BindVertexArray(g_device.empty_layout); } if(picture(kept[j])!=first[j]) bad++; } std::printf("600 random switches: %d wrong, GL error 0x%x\n",bad,gl.GetError());
  // A refusal has to lead back to whole programs.
  g_stages.separate=true; auto real=g_stages.GetProgramPipelineiv; (void)real; g_stages.GetProgramPipelineiv=[](GLuint,GLenum,GLint* p){ *p=0; }; Variant var; start_variant(var,1,keys[0]); finish_variant(var,1,keys[0],false); assert(var.program.id&&!var.program.pipeline&&!g_stages.separate&&var.done&&!g_variants_linking); gl.BufferData(GL_UNIFORM_BUFFER,sizeof(Constants),&cs[0],GL_STREAM_DRAW); std::printf("after a refusal: whole program, picture %s\n",picture(var.program)==first[0]?"right":"WRONG");
  return differ||bad; }
