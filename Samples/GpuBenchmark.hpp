#pragma once

#include "Core/File.hpp"
#include "Renderer/Renderer.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace be::bench {

struct Options {
    std::filesystem::path csv, cache;
    std::string capture,route="static",power="unknown";
    Extent size{1920,1080};
    uint32_t frames=1200,warmup=120,samples=0,lights=8,period=1200;
    bool detailed=false,validate=false,vsync=false,driven=true,occlusion=true;
    bool configured=false;
    bool cacheEnabled=true,reflections=false,hdr=false,bounds=false,discrete=false;
    FsrMode fsr=FsrMode::Off;
    bool fsrGeneration=false;
    LatencyMode latency=LatencyMode::Off;
    explicit operator bool() const {return !csv.empty();}
    bool parse(int& i,int argc,char** argv){
        const std::string_view arg(argv[i]);
        const auto value=[&]()->std::string_view {
            if(++i>=argc||!*argv[i])throw std::invalid_argument("Missing value for "+std::string(arg));
            return argv[i];
        };
        const auto number=[&](uint32_t low,uint32_t high){
            auto text=value();
            uint32_t v{};
            auto result=std::from_chars(text.data(),text.data()+text.size(),v);
            if(result.ec!=std::errc{}||result.ptr!=text.data()+text.size()||v<low||v>high)
                throw std::invalid_argument("Invalid number for "+std::string(arg));
            return v;
        };
        if(arg=="--gpu-benchmark"){
            if(!csv.empty())throw std::invalid_argument("Multiple GPU benchmark outputs");
            csv=fromUtf8(value());
        }
        else if(arg=="--gpu-period")period=number(4,100000);
        else if(arg=="--gpu-frames")frames=number(1,100000);
        else if(arg=="--gpu-warmup")warmup=number(0,10000);
        else if(arg=="--gpu-size")size={int(number(640,16384)),int(number(360,16384))};
        else if(arg=="--gpu-lights")lights=number(0,8);
        else if(arg=="--gpu-msaa"){
            samples=number(1,4);
            if(samples&(samples-1))throw std::invalid_argument("MSAA must be a power of two");
        }
        else if(arg=="--gpu-route"){
            route=value();
            if(route!="static"&&route!="turn"&&route!="stream"&&route!="weather"&&route!="cut"&&
               route!="entry"&&route!="knockdown")
                throw std::invalid_argument("Unknown camera route");
        }
        else if(arg=="--gpu-power")power=value();
        else if(arg=="--gpu-capture")capture=value();
        else if(arg=="--gpu-cache")cache=fromUtf8(value());
        else if(arg=="--gpu-no-cache")cacheEnabled=false;
        else if(arg=="--gpu-detail")detailed=true;
        else if(arg=="--gpu-validate")validate=true;
        else if(arg=="--gpu-vsync")vsync=true;
        else if(arg=="--gpu-cpu-draws")driven=false;
        else if(arg=="--gpu-no-hiz")occlusion=false;
        else if(arg=="--gpu-bounds")bounds=true;
        else if(arg=="--gpu-reflections")reflections=true;
        else if(arg=="--gpu-discrete")discrete=true;
        else if(arg=="--gpu-hdr")hdr=true;
        else if(arg=="--gpu-fsr-fg")fsrGeneration=true;
        else if(arg=="--gpu-fsr"){
            const auto m=value();
            if(m=="quality")fsr=FsrMode::Quality;
            else if(m=="balanced")fsr=FsrMode::Balanced;
            else if(m=="performance")fsr=FsrMode::Performance;
            else if(m=="native")fsr=FsrMode::NativeAA;
            else if(m=="ultra")fsr=FsrMode::UltraPerformance;
            else throw std::invalid_argument("Unknown FSR mode");
        }
        else if(arg=="--gpu-reflex")latency=LatencyMode::On;
        else return false;
        configured=true;
        return true;
    }
    void configure(RendererOptions& opt) const {
        if(!*this)return;
        if(opt.upscaling!=DlssMode::Native&&fsr!=FsrMode::Off)
            throw std::invalid_argument("Select a single upscaler");
        if(fsrGeneration&&opt.multiplier>1)throw std::invalid_argument("Select a single frame generator");
        if(samples)opt.maxSamples=samples;
        opt.persistPipelineCache=cacheEnabled;
        opt.pipelineCacheDirectory=cache;
        opt.detailedTimings=detailed;
        opt.vsync=vsync;
        opt.validation|=validate;
        opt.rayReflections=reflections;
        opt.hdrOutput=hdr;
        opt.fsr=fsr;
        opt.fsrGeneration=fsrGeneration;
        opt.reflex=latency;
    }
    void configure(SceneView& view) const {
        if(!*this)return;
        view.gpuDriven=driven;
        view.occlusionCulling=occlusion;
        view.lights=view.lights.first(std::min<size_t>(view.lights.size(),lights));
    }
    const char* shot(uint32_t index) const {
        return !capture.empty()&&index+1==frames+warmup ? capture.c_str() : nullptr;
    }
};

// Deterministic rain, runoff and drying. The first four frames retain the
// dry-surface control, so the first drops can be compared independently.
inline void weather(SceneView& view,uint32_t frame){
    auto& sky=view.environment;
    sky.enabled=true;
    sky.clouds=true;
    auto& sample=sky.weather;
    const auto phase=frame%360;
    const auto wet=std::min(std::clamp((float(phase)-4.f)/80.f,0.f,1.f),
                            std::clamp((340.f-float(phase))/170.f,0.f,1.f));
    const auto rain=std::max(std::clamp((150.f-float(phase))/45.f,0.f,1.f),
                             std::clamp((float(phase)-330.f)/30.f,0.f,1.f));
    sample.state.cover=.25f+.55f*rain;
    sample.state.density=.75f;
    sample.state.rain=.7f*rain;
    sample.wetness=wet;
    sample.water={wet,wet*.8f,wet*.9f,wet*wet};
    sample.displacement={float(frame)/30.f,float(frame)/60.f};
}

struct Load {
    uint64_t tiles{},queued{},resident{},rejected{};
    double physics{},commit{},ready{};
    uint64_t desired{},uploaded{},commits{},cancelled{};
    bool focusReady=true;
};

class Recorder {
    using Clock=std::chrono::steady_clock;
    struct Sample {
        FrameKey key;
        FrameTimings timings;
        MemoryUse heap;
        Load load;
        double interval{},cpu{};
        uint64_t rendered{},presented{};
        float hour{},exposure{};
        bool motion{},hud{};
        size_t lights{};
        bool capture{};
    };
    const Options& options_;
    const RendererOptions& config_;
    std::vector<Sample> rows_;
    Clock::time_point last_{};
    std::string scene_;
    uint64_t seed_{};
    uint32_t completed_{};
    static std::string quoted(std::string_view text){
        std::string s="\"";
        for(auto c:text){
            if(c=='"')s+='"';
            s+=c;
        }
        return s+'"';
    }
    void write(const Renderer& renderer) const {
        const auto adapter=renderer.adapterInfo();
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out<<std::setprecision(9);
        out<<"version,build,scene,seed,route,frame,phase,submission,generation,adapter,vendor,device,driver,api,discrete,software,"
              "power,cache_in,validation,detail,vsync,msaa,width,height,render_width,render_height,hour,lights,"
              "shadows,reflections,mirrors,relit,driven,hiz,display,upscaling,external,dlss_request,fsr_request,"
              "fg_request,fsr_fg_request,reflex_request,sdk_rendered,sdk_presented,captured,presented,"
              "timed,counted,statistics,frame_ms,host_ms,wait_ms,acquire_ms,record_ms,submit_ms,present_ms,"
              "input_to_submit_ms,physics_ms,commit_ms,tiles,queued,rejected,world_bytes,heap_bytes,budget_bytes,"
              "staging_bytes,table_bytes,texture_bytes,picture_bytes,draws,calls,scene_triangles,scene_fragments,gpu_ms,"
              "period,exposure,hud,motion,bounds,lights_limit,cache_enabled,graphics_pipelines,compute_pipelines,"
              "graphics_init_ms,compute_init_ms,blas_init_ms,tlas_init_ms,materials_init_ms,"
              "growth_bytes,sparse_bytes,deferred_bytes,desired,uploaded_bytes,commits,cancelled,tile_ready_ms,focus_ready,"
              "shadow_updates,mirror_layers,rain_particles,source_triangles,lod_triangles,lod0,lod1,lod2,lod3";
        for(auto name:FrameTimings::names)out<<','<<name<<"_ms";
        for(auto name:FrameTimings::detailNames)out<<",detail_"<<name<<"_ms";
        out<<'\n';
        const auto field=[&](auto v,bool valid=true){out<<',';if(valid)out<<v;};
        for(size_t index=0;index<rows_.size();++index){
            const auto& row=rows_[index];
            const auto& t=row.timings;
            out<<1;
            field(BENGINE_CONFIG);
            field(quoted(scene_));field(seed_);field(options_.route);field(index);
            field(index<options_.warmup?"warmup":"sample");
            field(t.key.submission);field(t.key.generation);field(quoted(renderer.gpuName()));
            field(adapter.vendor);field(adapter.device);field(adapter.driver);field(adapter.api);
            field(adapter.discrete);field(adapter.software);field(quoted(options_.power));field(adapter.pipelineCacheBytes);
            field(config_.validation);field(config_.detailedTimings);field(config_.vsync);
            field(t.samples);field(t.width);field(t.height);field(t.renderWidth);field(t.renderHeight);
            field(row.hour);field(row.lights);field(t.rayShadows);field(t.rayReflections);
            field(t.mirrored);field(t.relit);field(t.gpuDriven);field(t.occlusion);
            field(int(t.output));field(t.upscaling);field(t.external);
            field(int(config_.upscaling));field(int(config_.fsr));field(config_.multiplier);
            field(config_.fsrGeneration);field(int(config_.reflex));
            field(row.rendered,t.external);field(row.presented,t.external);
            field(row.capture);field(t.presented);field(t.timed);field(t.countsValid);field(t.workValid);
            field(row.interval);field(row.cpu);field(t.wait);field(t.acquire,!t.external);
            field(t.record);field(t.submit);field(t.present,!t.external);field(t.inputToSubmit,t.inputTimed);
            field(row.load.physics);field(row.load.commit);field(row.load.tiles);field(row.load.queued);
            field(row.load.rejected);field(row.load.resident);
            field(row.heap.usedBytes);field(row.heap.budgetBytes);
            field(t.stagingBytes);field(t.uploads);field(t.textureBytes);field(t.pictureBytes);
            field(t.draws,t.countsValid);field(t.calls);field(t.passTriangles[FrameTimings::Scene],t.countsValid);
            field(t.work[FrameTimings::Scene].fragments,t.workValid);field(t.gpuTotal,t.timed);
            field(options_.period);field(row.exposure);field(row.hud);field(row.motion);field(options_.bounds);
            field(options_.lights);field(options_.cacheEnabled);
            // Initialization is measured once for the entire run, never folded into steady-state percentiles.
            field(adapter.graphicsPipelines,!index);field(adapter.computePipelines,!index);
            field(adapter.graphicsMs,!index);field(adapter.computeMs,!index);
            field(adapter.blasMs,!index);field(adapter.tlasMs,!index);field(adapter.materialsMs,!index);
            field(t.growthBytes);field(t.sparseBytes);field(t.deferredBytes);
            field(row.load.desired);field(row.load.uploaded);field(row.load.commits);field(row.load.cancelled);
            field(row.load.ready,row.load.commits!=0);field(row.load.focusReady);
            field(t.shadowUpdates);field(t.mirrorLayers);field(t.rainParticles);
            field(t.lod.sourceTriangles,t.countsValid);field(t.lod.submittedTriangles,t.countsValid);
            for(auto n:t.lod.draws)field(n,t.countsValid);
            for(auto ms:t.gpu)field(ms,t.timed);
            for(size_t i=0;i<t.detail.size();++i)field(t.detail[i],t.measured[i]);
            out<<'\n';
        }
        writeFileReplacing(options_.csv,out.str());
    }
public:
    Recorder(const Options& options,const RendererOptions& config,Renderer& renderer,
             Clock::time_point start,std::string scene,uint64_t seed=0)
        :options_(options),config_(config),last_(start),scene_(std::move(scene)),seed_(seed){
        if(!options)return;
        if(options.discrete&&!renderer.adapterInfo().discrete)throw std::runtime_error("Discrete GPU required");
        rows_.reserve(options.warmup+options.frames);
    }
    // A few tail submissions drain timestamps naturally. No additional
    // fence waits, readbacks or per-frame file I/O in performance runs.
    bool submitted(const Renderer& renderer,Clock::time_point begin,const SceneView& view,Load load={}){
        if(!options_)return false;
        const auto now=Clock::now();
        const auto key=renderer.lastSubmission();
        if(!key.submission)throw std::runtime_error("Benchmark frame was not submitted");
        if(rows_.size()<options_.frames+options_.warmup){
            const auto duration=[](auto d){return std::chrono::duration<double,std::milli>(d).count();};
            Sample row{};
            row.key=key;
            row.load=load;
            row.interval=duration(now-last_);
            row.cpu=duration(now-begin);
            row.heap=renderer.memoryUse();
            row.rendered=renderer.renderedFrames();
            row.presented=renderer.presentedFrames();
            row.hour=view.solarHour;
            row.exposure=view.exposureEV;
            row.hud=!view.overlay.empty();
            row.motion=view.showMotion;
            row.lights=view.lights.size();
            row.capture=options_.shot(uint32_t(rows_.size()))!=nullptr;
            rows_.push_back(row);
        }
        last_=now;
        const auto result=renderer.timings();
        if(result.key.submission){
            if(completed_>=rows_.size()||rows_[completed_].key!=result.key||!result.presented)
                throw std::runtime_error("Unmatched or dropped GPU result");
            rows_[completed_++].timings=result;
        }
        if(completed_==options_.frames+options_.warmup){
            write(renderer);
            return true;
        }
        if(key.submission>options_.frames+options_.warmup+16)throw std::runtime_error("No GPU results");
        return false;
    }
};
} // namespace be::bench
