#pragma once
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace be::ui {

// Input and layout for an in-engine inspector. The owner supplies labels,
// application-specific commands and a painter for its font and sprite atlas.
struct Inspector {
    // Tiles stand side by side, and a note is only there to be read.
    enum Kind { Action, Choice, Slider, Switch, Tile, Note };
    struct Rect {
        float x,y,w,h;
        bool contains(float px,float py) const {return px>=x&&py>=y&&px<x+w&&py<y+h;}
    };
    struct Item {
        int id;
        Kind kind;
        std::string name,value;
        float fraction{}; // Of a slider, or 1 for a switch or tile that is on.
        bool enabled=true;
        int across=2;     // Tiles to a line.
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

    // Rows of the page, from the top.
    void note(std::string name,std::string value={}){rows.push_back({0,Note,std::move(name),std::move(value)});}
    void action(int id,std::string name,std::string value={},bool enabled=true){
        rows.push_back({id,Action,std::move(name),std::move(value),0,enabled});
    }
    void choice(int id,std::string name,std::string value,bool enabled=true){
        rows.push_back({id,Choice,std::move(name),std::move(value),0,enabled});
    }
    void slider(int id,std::string name,float value,float min,float max,std::string shown,bool enabled=true){
        rows.push_back({id,Slider,std::move(name),std::move(shown),std::clamp((value-min)/(max-min),0.f,1.f),enabled});
    }
    void toggle(int id,std::string name,bool on,std::string shown,bool enabled=true){
        rows.push_back({id,Switch,std::move(name),std::move(shown),float(on),enabled});
    }
    void tile(int id,std::string name,int across,std::string value={},bool lit=false,bool enabled=true){
        rows.push_back({id,Tile,std::move(name),std::move(value),float(lit),enabled,std::max(1,across)});
    }

    // Places the rows. A page that would not fit gets lower ones. With tabs the
    // top stays where it is, so that they do not move from page to page.
    void layout(float w,float h){
        lines=(int(tabs.size())+Wide-1)/Wide;
        const float top=tabs.empty()?174.f:lines>1?166.f+float(lines)*44.f+10.f:236.f;
        const float room=h-(tabs.empty()?40.f:44.f)-top-Foot;
        float full=0;
        for(int pass=0;pass<2;++pass){
            const float tight=pass&&full>room?room/full:1.f;
            if(pass)boxes.clear();
            float y=0;
            for(size_t i=0;i<rows.size();){
                const auto& r=rows[i];
                size_t n=1;
                if(r.kind==Tile)while(n<size_t(r.across)&&i+n<rows.size()&&rows[i+n].kind==Tile&&rows[i+n].across==r.across)++n;
                const float high=(r.kind==Tile?46.f:r.kind==Note?34.f:67.f)*tight;
                if(pass)for(size_t k=0;k<n;++k){
                    const float dx=(width-36)/float(r.kind==Tile?r.across:1);
                    boxes.push_back({18+dx*float(k)+(r.kind==Tile?2.f:0.f),top+y,dx-(r.kind==Tile?4.f:0.f),high-5*tight});
                }
                y+=high;i+=n;
            }
            full=pass?y:std::max(y,1.f);
        }
        const float height=top+full+Foot;
        frame={left?32.f:w-width-32.f,tabs.empty()?std::max(20.f,(h-height)*.5f):22.f,width,height};
        focus=std::clamp(focus,0,std::max(0,int(rows.size())-1));
        if(!stops(focus))for(int i=0;i<int(rows.size());++i)if(stops(i)){focus=i;break;}
    }
    Rect tabBox(int i) const {
        const int count=int(tabs.size()),each=lines>1?(count+lines-1)/lines:std::max(1,count);
        const float dx=(width-(lines>1?36:60))/float(each),dy=lines>1?44.f:53.f;
        return {frame.x+(lines>1?18:30)+float(i%each)*dx,frame.y+(lines>1?166.f:160.f)+float(i/each)*dy,dx,dy-(lines>1?3.f:0.f)};
    }
    Rect rowBox(int i) const {
        if(i<0||i>=int(boxes.size()))return {};
        const auto& b=boxes[size_t(i)];
        return {frame.x+b.x,frame.y+b.y,b.w,b.h};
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
    // To the line above or below, at the same place in it as far as there is one.
    void move(int step){
        drag=-1;
        if(boxes.size()!=rows.size()||!stops(focus))return;
        const auto& at=boxes[size_t(focus)];
        int best=-1;
        for(const bool round:{false,true}){
            float least=1e9f;
            for(int i=0;i<int(rows.size());++i){
                if(!stops(i))continue;
                const auto& b=boxes[size_t(i)];
                const float down=(b.y-at.y)*float(step);
                if(round?down>=0:down<=0)continue;
                const float far=down*1000+std::abs(b.x+b.w*.5f-at.x-at.w*.5f);
                if(far<least)least=far,best=i;
            }
            if(best>=0)break;
        }
        if(best>=0)focus=best;
    }
    void select(int i){
        if(tabs.empty())return;
        tab=(i+int(tabs.size()))%int(tabs.size());
        focus=0;drag=-1;rows.clear();boxes.clear();
    }
    Command adjust(int step)const {
        if(focus<0||focus>=int(rows.size())||!rows[focus].enabled||!rows[focus].id)return {};
        return {rows[focus].id,step};
    }
    // Left and right: to the tile beside it, or what changes the value. Neither sets anything off.
    Command aside(int step){
        if(focus<0||focus>=int(rows.size()))return {};
        const auto kind=rows[focus].kind;
        if(kind==Tile){
            const int next=focus+step;
            if(next>=0&&next<int(rows.size())&&rows[next].kind==Tile)focus=next;
            return {};
        }
        return kind==Action||kind==Note?Command{}:adjust(step);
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
            if(!stops(i)||!box.contains(x,y))continue;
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
private:
    static constexpr int Wide=6;        // Tabs to a line.
    static constexpr float Foot=128;    // Two lines of help and the buttons.
    int lines=1;                        // Of tabs.
    std::vector<Rect> boxes;            // Of the rows, from the corner of the frame.
    bool stops(int i) const {return i>=0&&i<int(rows.size())&&rows[size_t(i)].kind!=Note;}
};
}
