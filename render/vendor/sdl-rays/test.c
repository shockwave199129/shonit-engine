#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu_rays.h>
#include <stdio.h>
#include "sh.h"
#define N 64
#define DIE(w) do{printf("FAILED %s: %s\n",w,SDL_GetError());fflush(stdout);return 1;}while(0)
int main(int c,char**v){
  setvbuf(stdout,NULL,_IONBF,0);
  SDL_SetLogPriorities(SDL_LOG_PRIORITY_INFO); if(!SDL_Init(SDL_INIT_VIDEO)) DIE("init");
  SDL_GPUDevice*g=SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL|SDL_GPU_SHADERFORMAT_SPIRV,c>1,c>2?v[2]:NULL);
  if(!g) DIE("device");
  bool dx=(SDL_GetGPUShaderFormats(g)&SDL_GPU_SHADERFORMAT_DXIL)!=0;
  printf("driver %s, rays %d\n",SDL_GetGPUDeviceDriver(g),SDL_GPUSupportsRayScenes(g));
  if(!SDL_GPUSupportsRayScenes(g)) return 2;
  SDL_PropertiesID p=SDL_CreateProperties(); SDL_SetNumberProperty(p,SDL_PROP_GPU_SHADER_CREATE_RAY_SCENE_NUMBER,1);
#define SH(n) .code=dx?n##_dxil:n##_spv,.code_size=dx?sizeof n##_dxil:sizeof n##_spv,.format=dx?SDL_GPU_SHADERFORMAT_DXIL:SDL_GPU_SHADERFORMAT_SPIRV,.entrypoint=#n
  SDL_GPUShader*vs=SDL_CreateGPUShader(g,&(SDL_GPUShaderCreateInfo){SH(vs_main),.stage=SDL_GPU_SHADERSTAGE_VERTEX});
  SDL_GPUShader*fs=SDL_CreateGPUShader(g,&(SDL_GPUShaderCreateInfo){SH(fs_main),.stage=SDL_GPU_SHADERSTAGE_FRAGMENT,.num_storage_buffers=2,.props=p});
  if(!vs||!fs) DIE("shader");
  SDL_GPUTexture*t=SDL_CreateGPUTexture(g,&(SDL_GPUTextureCreateInfo){.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,.usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,.width=N,.height=N,.layer_count_or_depth=1,.num_levels=1});
  SDL_GPUGraphicsPipeline*pl=SDL_CreateGPUGraphicsPipeline(g,&(SDL_GPUGraphicsPipelineCreateInfo){.vertex_shader=vs,.fragment_shader=fs,.target_info={.num_color_targets=1,.color_target_descriptions=&(SDL_GPUColorTargetDescription){.format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM}}});
  if(!pl) DIE("pipeline");
  SDL_GPUBuffer*b=SDL_CreateGPUBuffer(g,&(SDL_GPUBufferCreateInfo){.usage=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,.size=64});
  SDL_GPUTransferBuffer*up=SDL_CreateGPUTransferBuffer(g,&(SDL_GPUTransferBufferCreateInfo){.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,.size=64});
  SDL_GPUTransferBuffer*dn=SDL_CreateGPUTransferBuffer(g,&(SDL_GPUTransferBufferCreateInfo){.usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,.size=N*N*4});
  Uint32*m=SDL_MapGPUTransferBuffer(g,up,false); m[0]=77; SDL_UnmapGPUTransferBuffer(g,up);
  SDL_GPURayMesh*still=SDL_CreateGPURayMesh(g,2,false),*moves=SDL_CreateGPURayMesh(g,1,true);
  SDL_GPURayScene*s=SDL_CreateGPURayScene(g,10);
  if(!still||!moves||!s) DIE("rays");
  float quad[18]={0,0,0, 2,0,0, 0,2,0,  2,0,0, 2,2,0, 0,2,0};
  int bad=0;
  for(int f=0;f<40;f++){
    SDL_GPUCommandBuffer*cmd=SDL_AcquireGPUCommandBuffer(g);
    SDL_GPUCopyPass*cp=SDL_BeginGPUCopyPass(cmd);
    if(!f) SDL_UploadToGPUBuffer(cp,&(SDL_GPUTransferBufferLocation){up,0},&(SDL_GPUBufferRegion){b,0,64},false);
    SDL_EndGPUCopyPass(cp);
    if(!f&&!SDL_BuildGPURayMesh(cmd,still,quad)) DIE("still");
    float z=(float)(f%7), tri[9]={0,0,z, 4,0,z, 0,4,z};
    if(!SDL_BuildGPURayMesh(cmd,moves,tri)) DIE("moves");
    SDL_GPURayThing th[2]={{{1,0,0,1, 0,1,0,1, 0,0,1,3},9,still},{{1,0,0,4, 0,1,0,4, 0,0,1,0},200,moves}};
    if(!SDL_BuildGPURayScene(cmd,s,th,f==39?0:2)) DIE("scene");
    SDL_GPURenderPass*rp=SDL_BeginGPURenderPass(cmd,&(SDL_GPUColorTargetInfo){.texture=t,.load_op=SDL_GPU_LOADOP_CLEAR,.store_op=SDL_GPU_STOREOP_STORE},1,NULL);
    SDL_BindGPUGraphicsPipeline(rp,pl);
    SDL_BindGPUFragmentStorageBuffers(rp,0,(SDL_GPUBuffer*[]){b,SDL_GetGPURaySceneBuffer(s)},2);
    SDL_DrawGPUPrimitives(rp,3,1,0,0); SDL_EndGPURenderPass(rp);
    bool look=f%5==3||f==39;
    if(look){cp=SDL_BeginGPUCopyPass(cmd);SDL_DownloadFromGPUTexture(cp,&(SDL_GPUTextureRegion){.texture=t,.w=N,.h=N,.d=1},&(SDL_GPUTextureTransferInfo){.transfer_buffer=dn});SDL_EndGPUCopyPass(cp);
      SDL_GPUFence*fe=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);SDL_WaitForGPUFences(g,true,&fe,1);SDL_ReleaseGPUFence(g,fe);
      Uint8*px=SDL_MapGPUTransferBuffer(g,dn,false);
#define AT(x,y) (px+((y)*N+(x))*4)
      struct{int x,y,r,g,b;}w[]={{60,4,0,0,77},{10,10,9,1,8},{22,22,9,2,8},{36,36,200,1,5+f%7}};
      for(int i=0;i<4;i++){Uint8*q=AT(w[i].x,w[i].y);int r=w[i].r,gg=w[i].g,bb=w[i].b;if(f==39)r=gg=0,bb=77;if(q[0]!=r||q[1]!=gg||q[2]!=bb){bad++;printf("frame %d place %d: %d %d %d, not %d %d %d\n",f,i,q[0],q[1],q[2],r,gg,bb);}}
      SDL_UnmapGPUTransferBuffer(g,dn);
    } else SDL_SubmitGPUCommandBuffer(cmd);
  }
  SDL_ReleaseGPURayScene(g,s);SDL_ReleaseGPURayMesh(g,still);SDL_ReleaseGPURayMesh(g,moves);
  SDL_ReleaseGPUShader(g,vs);SDL_ReleaseGPUShader(g,fs);SDL_ReleaseGPUGraphicsPipeline(g,pl);SDL_ReleaseGPUTexture(g,t);SDL_ReleaseGPUBuffer(g,b);SDL_ReleaseGPUTransferBuffer(g,up);SDL_ReleaseGPUTransferBuffer(g,dn);
  SDL_DestroyGPUDevice(g); printf("%s\n",bad?"WRONG":"ALL RIGHT"); return bad;
}
