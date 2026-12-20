#include "Modules/VisualNovel/ReaderUI.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

namespace be::vn {
namespace {
constexpr Rect2D full{0,0,1600,900};
float cx(Rect2D b) { return b.x + b.w * .5f; }
float cy(Rect2D b) { return b.y + b.h * .5f; }
Color2D alpha(Color2D c, uint8_t a) { c.a = a; return c; }
struct PanelColors {
    Color2D paper, ink, muted, accent, marker, highlight;
};
PanelColors panelColors(const ReaderStyle& s, bool immersive) {
    if (immersive)
        return {s.shade,s.subtitle,alpha(s.subtitle,184),s.speaker,s.speaker,alpha(s.speaker,27)};
    return {s.paper,s.ink,s.muted,s.accent,s.marker,s.highlight};
}
std::string context(const Stage& stage) {
    std::string line = stage.date;
    if (!stage.chapter.empty()) line += (line.empty() ? "" : "    /    ") + stage.chapter;
    if (!stage.viewpoint.empty()) line += (line.empty() ? "" : "    /    ") + stage.viewpoint;
    return line;
}
std::string stamp(std::time_t time) {
    char text[32]{};
    std::tm t{};
#ifdef _WIN32
    if (localtime_s(&t, &time) != 0) return {};
#else
    if (!localtime_r(&time, &t)) return {};
#endif
    std::strftime(text, sizeof text, "%m/%d    %H:%M", &t);
    return text;
}
} // namespace

bool ReaderUI::compact() const {
    const auto& names = style_.sidePanelScenes;
    return std::find(names.begin(), names.end(), stage_.background) != names.end();
}

void ReaderUI::layout() {
    using enum Control;
    buttons_.clear();
    auto add = [&](Control action, Rect2D rect, size_t index=0) { buttons_.push_back({rect,action,index}); };
    if (confirming()) {
        add(Cancel, {583, 475, 206, 72});
        add(Accept, {811, 475, 206, 72});
    } else if (screen_ == Screen::Dialogue) {
        if (reader_.choosing()) {
            const int n = int(reader_.story().current().choices.size());
            // Keep the same choices in view while the toolbar has focus.
            if (selected_ < n) choiceFocus_ = selected_;
            const int first = std::clamp(choiceFocus_ - 2, 0, std::max(0, n - 5));
            for (int i = 0; i < n; ++i) {
                Rect2D box{};
                if (i >= first && i < first + 5)
                    box = {342, 338.f + 91.f * (i - first - (std::min(n, 5)-1)*.5f), 916, 75};
                add(Choice, box, i);
            }
        } else add(Continue, {1280, 812, 256, 66});
        float x = 68;
        for (auto a : {Auto, Skip, Log, Save, Load, Hide, Options, Title}) {
            if (a == Options && !style_.allowSettings) continue;
            add(a, {x, 811, 116, 66});
            x += 124;
        }
        if (!reader_.choosing() && style_.allowRetry && reader_.story().current().terminal()
            && lastChoice() < reader_.story().history().size())
            add(Retry, {1080, 811, 185, 66});
    } else if (screen_ == Screen::History) {
        for (size_t i = 0; i < entries_.size(); ++i)
            add(Visit, {142, 192.f + i * 139.f, 1316, 132}, entries_[i].visit);
        if (logFirst_) add(Older, {131, 766, 204, 62});
        if (logFirst_ + entries_.size() < reader_.logSize()) add(Newer, {363, 766, 204, 62});
        add(Back, {1256, 766, 192, 62});
    } else {
        const int first = std::clamp(selected_ - 1, 0, std::max(0, int(slots_.size()) - 4));
        for (int i = 0; i < int(slots_.size()); ++i) {
            Rect2D row{};
            if (i >= first && i < first + 4) row = {142, 189.f + (i-first) * 139.f, 1316, 126};
            add(Slot, row, i);
        }
        add(Back, {1256, 766, 192, 62});
    }
    selected_ = std::clamp(selected_, 0, int(buttons_.size()) - 1);
}

float ReaderUI::toolbarOpacity() const {
    if (!config_.immersive || toolbarFocused_) return 1.f;
    if (!config_.motion) return toolbarTime_ > 0 ? 1.f : 0.f;
    const float t = std::clamp(std::min((clock_-toolbarOpened_)/.14f,toolbarTime_/.28f),0.f,1.f);
    return t*t*(3-2*t);
}

void ReaderUI::subtitleText(std::string_view text, Point2D at, TextStyle font,
                            float wrap, size_t visible) {
    auto shadow = font;
    shadow.color = alpha(style_.shade, uint8_t(font.color.a * .84f));
    r_.text(text,{at.x+1,at.y+2},shadow,wrap,visible);
    r_.text(text,at,font,wrap,visible);
}

void ReaderUI::subtitles() {
    const auto& s = style_;
    const auto& p = reader_.story().current();
    const auto& playback = reader_.playback();
    const auto& controls = confirming() ? underModal_ : buttons_;
    const int focus = confirming() ? beforePrompt_ : selected_;
    const float bar = toolbarOpacity();
    const auto clear = alpha(s.shade,0);
    const bool choosing = reader_.choosing();
    if (choosing) {
        r_.fill(full,alpha(s.shade,107));
        const float top = 338 - 45.5f * (std::min(5, int(p.choices.size())) - 1);
        const TextStyle promptFont{23,s.subtitle,3};
        subtitleText(s.choicePrompt,{800-r_.measure(s.choicePrompt,promptFont).x/2,top-81},promptFont);
    } else {
        const bool small = compact();
        const float x = small ? 116.f : 148.f;
        float wrap = small ? 702.f : 1240.f;
        TextStyle font{config_.textSize,s.subtitle,1.2f,config_.textSize*1.53f};
        // Lay out the whole line, so typewriter text never jumps as it grows.
        while (font.size > 16 && r_.measure(p.text,font,wrap).y > 174) {
            --font.size;
            font.lineHeight = font.size * 1.48f;
        }
        const float h = r_.measure(p.text,font,wrap).y;
        const float lines = std::round(h / font.lineHeight);
        if (lines > 1) {
            const float balanced = std::min(wrap,r_.measure(p.text,font).x/lines + 1.5f*font.size);
            if (r_.measure(p.text,font,balanced).y <= h) wrap = balanced;
        }
        const float y = std::min(720.f,814.f-h);
        const float nameY = y-52;
        // Keep important lower-right details clear in side-composed scenes.
        const auto shade = [&](float from, float to, int a, int b) {
            const auto c1 = alpha(s.shade,uint8_t(a)), c2 = alpha(s.shade,uint8_t(b));
            const float edge = small ? 754.f : 1600.f;
            r_.gradient({0,from,edge,to-from},c1,c2);
            if (small) r_.gradient({edge,from,408,to-from},c1,clear,c2,clear);
        };
        // Keep the lighting stable as narration alternates with spoken lines.
        shade(nameY-166,nameY-92,0,36);
        shade(nameY-92,nameY+16,36,138);
        shade(nameY+16,805,138,175);
        shade(805,900,175,178);
        if (!p.speaker.empty()) {
            const TextStyle nameFont{23,s.speaker,3};
            subtitleText(p.speaker,{x,nameY},nameFont);
            const float end = x+r_.measure(p.speaker,nameFont).x;
            r_.line({end+17,nameY+14},{end+59,nameY+14},alpha(s.speaker,127));
        }
        const float inset = p.text.starts_with("「") ? font.size*.42f : 0;
        subtitleText(p.text,{x-inset,y},font,wrap,playback.visible());

        if (!bar && toastTime_ <= 0) {
            const auto mode = playback.mode();
            const auto edge = small ? 814.f : 1460.f;
            const std::string_view tag = mode == Mode::Auto ? "自动" : mode == Mode::Skip ? "快进" :
                !playback.revealed() ? "" : p.terminal() ? std::string_view(s.finishText) :
                !p.choices.empty() ? "选择" : std::string_view(p.turn);
            if (!tag.empty()) {
                const TextStyle mark{18,alpha(s.subtitle,208),2};
                subtitleText(tag,{edge-28-r_.measure(tag,mark).x,828},mark);
            }
            if (playback.revealed() && mode == Mode::Manual) {
                if (!tag.empty()) paint_.plane(edge,839,9,alpha(s.subtitle,170));
                else if (config_.hints) {
                    const float end = x-inset+r_.measure(p.text,font,wrap).x;
                    paint_.plane(end+22,y+h-font.lineHeight+.6f*font.size,7,alpha(s.subtitle,145));
                }
            }
        }
    }

    // Context appears briefly on a new chapter/date, then only on demand.
    const float header = std::max(bar, config_.motion ? std::min(1.f,headingTime_/.6f) :
                                                      (headingTime_ > 0 ? 1.f : 0.f));
    if (!choosing && header > 0) {
        auto text = context(stage_);
        if (bar > 0 && reader_.previouslyRead()) text += "    /    已读";
        if (!text.empty()) {
            const TextStyle label{18,alpha(s.subtitle,uint8_t(223*header)),1.5f};
            const float end = std::min(1600.f, 95+r_.measure(text,label).x);
            const auto tint = alpha(s.shade,uint8_t(148*header));
            r_.gradient({0,0,end,145},tint,clear);
            if (end<1600) r_.gradient({end,0,240,145},tint,clear,clear,clear);
            subtitleText(text,{65,43},label);
        }
    }
    if (bar > 0) r_.gradient({0,765,1600,135},clear,alpha(s.shade,uint8_t(219*bar)));
    for (int i=0;i<int(controls.size());++i) {
        const auto& b=controls[i];
        if (b.action==Control::Choice) {
            if (b.box.w>0) drawChoice(b,i==focus);
        } else if (bar>0) toolbar(b,i==focus);
    }
}

void ReaderUI::drawChoice(const Button& b, bool active) {
    const auto& s = style_;
    const auto box = b.box;
    if (config_.immersive) {
        const auto fill = alpha(active ? s.accent : s.shade, active ? 152 : 100);
        const auto clear = alpha(fill,0);
        const float end = box.x + box.w;
        r_.gradient({box.x, box.y, 100, box.h},clear,fill,clear,fill);
        r_.fill({box.x+100,box.y,box.w-200,box.h},fill);
        r_.gradient({end-100,box.y,100,box.h},fill,clear,fill,clear);
        r_.line({box.x+78,box.y+box.h},{end-78,box.y+box.h},alpha(s.speaker,active?152:55));
    } else {
        r_.fill({box.x+2,box.y+4,box.w,box.h}, {13,25,29,56});
        r_.fill(box, active ? s.accent : alpha(s.paper, 245));
    }
    const auto fg = config_.immersive ? alpha(s.subtitle, active ? 255 : 211) : active ? s.paper : s.ink;
    const auto label = std::to_string(b.index + 1);
    paint_.centered(label.size()==1 ? "0"+label : label, box.x+49, cy(box), {21,fg,1});
    r_.line({box.x+90,box.y+19},{box.x+90,box.y+56}, alpha(fg,110));
    const auto& text = reader_.story().current().choices[b.index].caption;
    TextStyle f{25,fg,1,34};
    while (f.size>16 && r_.measure(text,f,745).y>68) { --f.size; f.lineHeight-=2; }
    r_.text(text,{box.x+124, cy(box)-r_.measure(text,f,745).y*.5f+1},f,745);
    if (active) paint_.plane(box.x+box.w-39,cy(box),14,s.paper);
}

void ReaderUI::toolbar(const Button& b, bool active) {
    using enum Control;
    const auto& s = style_;
    const auto& pg = reader_.story().current();
    const auto mode = reader_.playback().mode();
    const bool on = (b.action == Auto && mode == Mode::Auto) || (b.action == Skip && mode == Mode::Skip);
    const auto c = config_.immersive ? alpha(on || active ? s.speaker : s.subtitle,
        uint8_t((active || on ? 245 : 181) * toolbarOpacity())) :
        on ? s.marker : active ? s.accent : s.ink;
    const float x = cx(b.box), y = cy(b.box);
    if (b.action == Continue) {
        auto label = mode != Mode::Manual ? "停止播放" : !reader_.playback().revealed() ? "显示整句" :
            pg.terminal() ? style_.finishText.c_str() : !pg.turn.empty() ? pg.turn.c_str() :
            pg.choices.empty() ? "下一句" : "选择";
        paint_.alignedRight(label, 1463, y, {20,c,2});
        paint_.plane(1495 + (config_.motion ? 2.6f * std::sin(clock_*2.4f) : 0), y, 13, c);
        return;
    }
    std::string_view label;
    switch (b.action) {
    case Auto: label = "自动"; break;
    case Skip: label = "快进"; break;
    case Log: label = "回看"; break;
    case Save: label = "存档"; break;
    case Load: label = "读档"; break;
    case Hide: label = "隐藏"; break;
    case Options: label = "设置"; break;
    case Title: label = "标题"; break;
    case Retry: label = "回到选择"; break;
    default: return;
    }
    const float z = x - 31;
    auto line = [&](float a,float h,float e,float j) {r_.line({z+a,y+h},{z+e,y+j},c);};
    auto triangle = [&](float a) {r_.triangle({z+a,y-7},{z+a,y+7},{z+a+9,y},c);};
    switch (b.action) {
    case Auto:
        if (on) { r_.fill({z-6,y-7,4,14},c); r_.fill({z+2,y-7,4,14},c); }
        else triangle(-4);
        break;
    case Skip: triangle(-9); triangle(0); break;
    case Log:
        for (auto j : {-6.f,0.f,6.f}) {line(-8,j,-6,j);line(-2,j,9,j);}
        break;
    case Save: case Load: {
        line(-8,3,-8,8);line(-8,8,8,8);line(8,8,8,3);line(0,-9,0,3);
        const float v = b.action == Save ? 3.f : -9.f;
        line(-5,v==3?-2.f:-4.f,0,v);line(5,v==3?-2.f:-4.f,0,v);
        break;
    }
    case Hide:
        for (auto j : {-1.f,1.f}) {
            line(-10,0,-4,5*j);line(-4,5*j,4,5*j);line(4,5*j,10,0);
        }
        r_.fill({z-2,y-2,4,4},c);
        break;
    case Options:
        line(-8,-4,8,-4);line(-8,4,8,4);r_.fill({z-4,y-7,3,6},c);r_.fill({z+1,y+1,3,6},c);
        break;
    case Title:
        line(-9,0,0,-8);line(0,-8,9,0);line(-6,-2,-6,8);line(6,-2,6,8);line(-6,8,6,8);
        break;
    default: break;
    }
    paint_.centered(label, b.action==Retry ? x : x + 11, y, {20,c,2});
    if (active || on) r_.fill({x-39,y+20,78,2},c);
}
void ReaderUI::dialogue() {
    if (config_.immersive) return subtitles();
    const auto& s = style_;
    const auto& p = reader_.story().current();
    const bool small = compact();
    const float width = small ? 790.f : 1480.f;
    const float y = small ? 553.f : 610.f;
    const float rightEdge = 60 + width;
    const auto paper = s.paper;
    const auto accent = s.accent;
    if (!stage_.date.empty() || !stage_.chapter.empty()) {
        const float lift = headingTime_ > .63f ? (headingTime_ - .63f) * 60 : 0;
        const auto& label = stage_.date;
        const float w = 78 + std::max(r_.measure(label,{21,accent,2}).x,
                                       r_.measure(stage_.chapter,{17,s.ink,2}).x);
        r_.fill({61,0,w,106-lift}, {14,27,33,33});
        r_.fill({60,0,w,103-lift},alpha(paper,235));
        r_.fill({60,0,5,103-lift},s.marker);
        paint_.centered(label,60+w/2,35-lift,{21,accent,2});
        paint_.centered(stage_.chapter,60+w/2,72-lift,{17,s.ink,2});
    }
    r_.fill({62,y+5,width,790-y},{4,20,32,42});
    r_.fill({60,y,width,790-y},paper);
    r_.fill({60,y,width,2},accent);
    const auto& who = p.speaker.empty() ? s.narration : p.speaker;
    const float labelWidth = std::max(167.f, 76 + r_.measure(who,{25,paper,4}).x);
    r_.fill({98,y-24,labelWidth,51},accent);
    r_.triangle({98+labelWidth,y-24},{98+labelWidth,y+27},{114+labelWidth,y-24},accent);
    r_.fill({98,y-24,4,51},s.marker);
    paint_.centered(who,98+labelWidth*.5f,y+1,{25,paper,4});
    if (!stage_.viewpoint.empty() && stage_.viewpoint != who)
        paint_.alignedRight(stage_.viewpoint + "  /  " + s.voiceMark, rightEdge-42, y+31, {17, s.muted, 1.6f});
    const float wrap = width-105;
    TextStyle text{config_.textSize,s.ink,1.3f,config_.textSize*1.55f};
    const float available = 775-y-57;
    while (text.size>16 && r_.measure(p.text,text,wrap).y>available) {
        --text.size;
        text.lineHeight = text.size * 1.47f;
    }
    const float h = r_.measure(p.text,text,wrap).y;
    const float ty = y+55+std::max(0.f,(available-h)*.22f);
    r_.text(p.text,{109,ty},text,wrap,reader_.playback().visible());
    if (reader_.previouslyRead()) paint_.alignedRight("已读",rightEdge-41,761,{15,s.muted,1});
    r_.fill({62,811,1480,72},{5,22,38,43});
    r_.fill({60,808,1480,72},paper);
    r_.fill({60,808,1480,1},alpha(accent,150));
    if (reader_.choosing()) {
        r_.fill({0,0,1600,y-24},{10,19,31,105});
        r_.gradient({0,y-24,1600,24},{10,19,31,105},{10,19,31,0});
        const float top = 338 - 45.5f * (std::min(5, int(p.choices.size())) - 1);
        paint_.centered(style_.choicePrompt,800,top-77,{24,paper,4});
    }
    const auto& controls = confirming() ? underModal_ : buttons_;
    const int focus = confirming() ? beforePrompt_ : selected_;
    for (int i=0; i<int(controls.size()); ++i) {
        const auto& b=controls[i];
        if (b.action==Control::Choice) {
            if (b.box.w > 0) drawChoice(b,i==focus);
        } else toolbar(b,i==focus);
    }
}

void ReaderUI::panel() {
    const auto s = panelColors(style_,config_.immersive);
    const auto color = s.accent;
    const bool log = screen_ == Screen::History, save = screen_ == Screen::Save;
    if (config_.immersive) {
        r_.gradient(full,alpha(s.paper,174),alpha(s.paper,208));
    } else {
        r_.fill(full,{11,24,33,104});
        r_.fill({78,50,1444,801},alpha(s.paper,250));
        r_.fill({78,50,1444,4},color);
    }
    r_.text(log ? "对话回看" : save ? "保存进度" : "读取存档",{146,100},{36,s.ink,6});
    const std::string detail = log ? (entries_.empty() ? "暂无记录" :
        std::to_string(logFirst_ + 1) + " - " + std::to_string(logFirst_+entries_.size()) +
        "    /    " + std::to_string(reader_.logSize())) : save ? "SAVE" : "LOAD";
    paint_.alignedRight(detail,1452,124,{19,color,3});
    r_.line({145,164},{1455,164},alpha(color,88));
    r_.fill({145,163,64,3},s.marker);
    const auto& controls = confirming() ? underModal_ : buttons_;
    const int focus = confirming() ? beforePrompt_ : selected_;
    if (log && entries_.empty()) paint_.centered("读完第一句后，内容会留在这里。",800,426,{24,s.muted,1});
    if (save) r_.text("自动存档随剧情推进更新。",{150,783},{19,s.muted,1});
    if (!log && !save) r_.text("选择一份记录继续阅读。",{150,783},{19,s.muted,1});
    for (int i=0; i<int(controls.size()); ++i) {
        const auto& [box, action, index] = controls[i];
        if (box.w <= 0) continue;
        const bool active = i == focus;
        const auto c = active ? color : s.ink;
        const float x=box.x, y=box.y;
        if (active) {
            if (action==Control::Slot || action==Control::Visit) {
                r_.fill(box,s.highlight);
                r_.fill({x,y,4,box.h},color);
            }
            paint_.plane(x-25,cy(box),11,color);
        }
        if (action==Control::Slot) {
            const auto& slot = slots_[index];
            auto label = index ? (index<10 ? "0" : "")+std::to_string(index) : std::string("自动");
            paint_.centered(label,x+68,cy(box),{23,(!index && save) ? s.muted : c,2});
            if (slot.state==SlotState::Available) {
                scene({x+140,y+9,192,108},slot.stage,true);
                r_.text(context(slot.stage),{x+370,y+22},{18,color,1.1f});
                auto name = slot.speaker.empty() ? "" : slot.speaker + "    ";
                r_.text(utf8::excerpt(name+slot.text,34),{x+370,y+66},{22,c,.6f});
                paint_.alignedRight(stamp(slot.modified),x+box.w-28,y+34,{16,s.muted,.6f});
                if (slot.migrated) paint_.alignedRight("旧版", x+box.w-28, y+85, {16,s.marker,1});
            } else {
                r_.fill({x+140,y+9,192,108},alpha(s.accent,14));
                paint_.centered("·   ·   ·",x+236,cy(box),{20,s.muted});
                r_.text(slot.state==SlotState::Empty?"暂无记录":"存档无法读取",
                        {x+370,cy(box)-12},{22,s.muted,2});
            }
        } else if (action==Control::Visit) {
            // Visit buttons carry the absolute rewind position, while entries_
            // holds only the visible rows.
            const auto& entry = entries_.at(index - logFirst_);
            const auto& who = !entry.speaker.empty() ? entry.speaker :
                entry.stage.viewpoint.empty() ? std::string_view(style_.narration) : std::string_view(entry.stage.viewpoint);
            r_.text(who,{x+28,y+16},{21,c,1.2f});
            paint_.alignedRight(context(entry.stage),x+box.w-27,y+28,{16,s.muted,.8f});
            TextStyle f{22,s.ink,.55f,32};
            while (f.size>15 && r_.measure(entry.text,f,1254).y>68) {
                --f.size;
                f.lineHeight=f.size*1.38f;
            }
            r_.text(entry.text,{x+28,y+54},f,1254);
            if (!entry.chosen.empty()) {
                paint_.plane(x+40,y+102,10,s.marker);
                r_.text(utf8::excerpt(entry.chosen,48),{x+66,y+90},{20,s.marker,1});
            }
        } else {
            paint_.centered(action==Control::Older ? "往前翻" : action==Control::Newer ? "往后翻" : "返回",
                     cx(box),cy(box),{22,c,3});
            if (active) r_.fill({cx(box)-43,cy(box)+22,86,1},c);
            continue;
        }
        r_.line({x,y+box.h},{x+box.w,y+box.h},alpha(color,57));
    }
}

void ReaderUI::modal() {
    const auto s=panelColors(style_,config_.immersive);
    r_.fill(full,{12,22,31,129});
    r_.fill({428,290,744,306},alpha(s.paper,config_.immersive ? 211 : 255));
    if (!config_.immersive) r_.fill({428,290,744,4},s.accent);
    const char* message=prompt_==Prompt::Overwrite ? "要覆盖这个存档吗？" :
        prompt_==Prompt::Title ? "要回到标题吗？" : "从这里重新阅读？";
    paint_.centered(message,800,365,{29,s.ink,3});
    const char* note=prompt_==Prompt::Overwrite ? "原来的手动记录将被替换。" :
        prompt_==Prompt::Title ? "回到标题后，可从存档继续阅读。" : "之后的阅读进度会退回到所选的这一句。";
    paint_.centered(note,800,424,{19,s.muted,1});
    r_.line({503,461},{1097,461},alpha(s.accent,70));
    for (int i=0;i<2;++i) {
        auto box=buttons_[i].box;
        paint_.centered(i?"确认":"取消",cx(box),cy(box),{24,selected_==i?s.accent:s.muted,5});
        if (selected_==i) paint_.plane(box.x+36,cy(box),11,s.accent);
    }
}

void ReaderUI::draw() {
    if (!titleBrowser_) scene(full,stage_,false);
    if (hidden_) return;
    if (screen_==Screen::Dialogue) dialogue();
    else panel();
    if (confirming()) modal();
    if (toastTime_ > 0) {
        if (config_.immersive) {
            const float a = config_.motion ? std::min(1.f,toastTime_/.28f) : 1.f;
            const TextStyle font{18,alpha(style_.subtitle,uint8_t(240*a)),1.4f};
            const float x = 800 - r_.measure(toast_,font).x/2;
            if (screen_ == Screen::Dialogue && !reader_.choosing())
                r_.gradient({0,0,1600,125},alpha(style_.shade,uint8_t(158*a)),alpha(style_.shade,0));
            subtitleText(toast_,{x,49},font);
            return;
        }
        float w = 56 + r_.measure(toast_,{21,style_.paper,1}).x;
        r_.fill({800-w/2,55,w,56},alpha(style_.ink,230));
        paint_.centered(toast_,800,83,{21,style_.paper,1});
    }
}
} // namespace be::vn
