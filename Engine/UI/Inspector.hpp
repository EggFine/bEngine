#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace be::ui {

// Input and layout for an in-engine inspector. The owner supplies labels,
// application-specific commands and a painter for its font and sprite atlas.
struct Inspector {
    enum Kind { Action, Choice, Slider, Switch };
    struct Rect {
        float x,y,w,h;
        bool contains(float px,float py) const {return px>=x&&py>=y&&px<x+w&&py<y+h;}
    };
    struct Item {
        int id;
        Kind kind;
        std::string name,value;
        float fraction{};
        bool enabled=true;
    };
    struct Command {
        int id{},step{};
        float fraction=-1;
    };
    static constexpr int hide=-1,restore=-2,dock=-3,tabId=-10;
    std::vector<std::string> tabs;
    std::vector<Item> rows;
    int tab{},focus{},drag=-1;
    bool left{};
    Rect frame{};
    static constexpr float width=488.f;
    void layout(float w,float h){
        const float height=(tabs.empty()?198.f:270.f)+float(rows.size())*67.f+102.f;
        frame={left?32.f:w-width-32.f,std::max(20.f,(h-height)*.5f),width,height};
        focus=std::clamp(focus,0,std::max(0,int(rows.size())-1));
    }
    Rect tabBox(int i) const {
        const float dx=(width-60)/std::max(1,int(tabs.size()));
        return {frame.x+30+i*dx,frame.y+160,dx,53};
    }
    Rect rowBox(int i) const {
        return {frame.x+18,frame.y+(tabs.empty()?174:236)+67.f*i,width-36,62};
    }
    Rect sliderBox(int i) const {
        auto r=rowBox(i);
        return {r.x+159,r.y,184,r.h};
    }
    Rect button(int id)const{
        if(id==hide)return {frame.x+width-104,frame.y+18,84,54};
        if(id==dock)return {frame.x+22,frame.y+frame.h-77,145,58};
        return {frame.x+width-208,frame.y+frame.h-77,187,58};
    }
    void move(int step){
        drag=-1;
        if(!rows.empty())focus=(focus+step+int(rows.size()))%int(rows.size());
    }
    void select(int i){
        if(tabs.empty())return;
        tab=(i+int(tabs.size()))%int(tabs.size());
        focus=0;drag=-1;rows.clear();
    }
    Command adjust(int step)const {
        if(focus<0||focus>=int(rows.size())||!rows[focus].enabled)return {};
        return {rows[focus].id,step};
    }
    Command point(float x,float y,bool down){
        if(drag>=0&&drag<int(rows.size())){
            auto box=sliderBox(drag);
            return {rows[drag].id,0,std::clamp((x-box.x)/box.w,0.f,1.f)};
        }
        if(down){
            for(auto id:{hide,dock,restore})if(button(id).contains(x,y))return {id};
            for(int i=0;i<int(tabs.size());++i)if(tabBox(i).contains(x,y))return {tabId,i};
        }
        for(int i=0;i<int(rows.size());++i){
            const auto box=rowBox(i);
            if(!box.contains(x,y))continue;
            focus=i;
            if(!down||!rows[i].enabled)return {};
            if(rows[i].kind==Slider&&x>=sliderBox(i).x-8&&x<=sliderBox(i).x+sliderBox(i).w+8){
                drag=i;return point(x,y,false);
            }
            const bool back=rows[i].kind==Choice&&x<box.x+box.w-185;
            return {rows[i].id,back?-1:1};
        }
        return {};
    }
};
}
