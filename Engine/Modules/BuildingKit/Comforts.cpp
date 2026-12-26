#include "Modules/BuildingKit/Joinery.hpp"

#include <algorithm>
#include <cmath>

// Furniture to lie, sit, eat and wash at.
namespace be::building::kit {
namespace {
using B = Builder;
constexpr float T = .018f; // A board.
Stuff faded(Stuff s, float by) { return {s.surface, s.tint * by}; }
const Stuff sheet{Surface::Cloth, {.42f, .39f, .32f}}, mat{Surface::Cloth, {.40f, .325f, .185f}}, white{Surface::Board, {.52f, .52f, .49f}};

using V=glm::vec3;
constexpr V X{1,0,0},Y{0,1,0},Z{0,0,1};

// A pair of fabric skins meets at an inset seam. Use the same sampled
// surface for the lighting normals and the silhouette, including the tufts.
template<class Point,class Dye>
void fabricGrid(Builder& b,int columns,int rows,Point point,Dye dye,bool reverse=false){
    const auto sample=[&](int i,int j){return point(float(i)/float(columns),float(j)/float(rows));};
    const auto normal=[&](int i,int j){
        const auto across=sample(std::min(columns,i+1),j)-sample(std::max(0,i-1),j);
        const auto down=sample(i,std::min(rows,j+1))-sample(i,std::max(0,j-1));
        return glm::normalize(reverse?glm::cross(across,down):glm::cross(down,across));
    };
    struct Node { V p,n,tint;glm::vec2 uv; };
    std::vector<Node> a(size_t(columns+1)),c(size_t(columns+1));
    for(int j=0;j<=rows;++j){
        for(int i=0;i<=columns;++i){
            const glm::vec2 uv{float(i)/float(columns),float(j)/float(rows)};
            c[size_t(i)]={sample(i,j),normal(i,j),dye(uv.x,uv.y),uv};
        }
        if(j)for(int i=0;i<columns;++i){
            const size_t l=size_t(i+int(reverse)),r=size_t(i+int(!reverse));
            const std::array<glm::vec2,4> pattern{a[l].uv,c[l].uv,c[r].uv,a[r].uv};
            b.soft(Surface::Textile,{a[l].p,c[l].p,c[r].p,a[r].p},{a[l].n,c[l].n,c[r].n,a[r].n},
                   glm::normalize(a[r].p-a[l].p),{a[l].tint,c[l].tint,c[r].tint,a[r].tint},&pattern);
        }
        a.swap(c);
    }
}

void cushion(Bench& k,Stuff cloth,V centre,V across,V down,float depth,bool tuft=false){
    const V front=glm::normalize(glm::cross(down,across));
    const int nx=k.level?6:12,ny=k.level?4:8;
    const auto seam=[&](float u,float v){
        const float x=2*u-1,z=2*v-1;
        return centre+.5f*(across*x*(1-.072f*z*z)+down*z*(1-.095f*x*x));
    };
    const auto dent=[&](float u,float v){
        if(!tuft)return 0.f;
        const float x=std::abs(u-.5f)-.25f,y=v-.5f;
        return std::exp(-166.f*(x*x+y*y));
    };
    for(bool back:{false,true}){
        const auto point=[&](float u,float v){
            const float swell=std::sqrt(std::max(0.f,16*u*(1-u)*v*(1-v)));
            const float loft=std::sqrt(swell)*(1.f-.37f*dent(u,v))+.04f*swell*std::cos(12.f*u+3.f*v);
            return seam(u,v)+front*(depth*(back?-.5f:.5f)*loft);
        };
        fabricGrid(k.b,nx,ny,point,[&](float u,float v){
            const float patch=std::min({u,1-u,v,1-v});
            return cloth.tint*((.71f+.29f*std::min(1.f,patch*9))*(1.f-.28f*dent(u,v)));
        },back);
        if(tuft&&!back&&!k.level)for(float u:{.25f,.75f}){
            const V p=point(u,.5f);
            k.rod(faded(cloth,.44f),p-front*.003f,p+front*.010f,.016f,12);
            k.rod(faded(cloth,1.19f),p+front*.009f,p+front*.014f,.013f,12);
        }
    }
    if(k.level)return;
    for(float side:{0.f,1.f})for(int i=0;i<6;++i){
        const float a=float(i)/6,z=float(i+1)/6;
        for(bool horizontal:{false,true}){
            const auto at=[&](float t){return horizontal?seam(t,side):seam(side,t);};
            k.rod(faded(cloth,1.26f),at(a),at(z),.004f,5,false);
        }
    }
}

// A rumpled, turned-back duvet. The low edge sits on the mat, the
// contrasting fold wanders laterally across the bed with the fabric.
void bedding(Bench& k,V at,V across,V down,float width,float length,Stuff cloth,int hue){
    const int nx=k.level==0?26:k.level==1?14:8,ny=k.level==0?22:k.level==1?12:8;
    const auto point=[&](float u,float v){
        const float x=u*2-1,phase=5.7f*u+float(hue);
        const float edge=std::min({u,1-u,v,1-v});
        const float loft=std::sqrt(std::min(1.f,edge*12));
        const float fold=v-.145f-.032f*std::sin(phase);
        const float folds=.018f*std::sin(16*u+3*v+phase)+.012f*std::cos(22*v-6*u)+.008f*std::sin(36*u+8*v);
        const float y=loft*(.086f+folds+.083f*std::exp(-86*fold*fold))+.007f;
        const float z=length*(.155f+.285f*v)+.01f*std::sin(18*u)-(.35f-.22f*x+.065f*std::sin(phase))*(1-v);
        return at+across*(x*(width*.5f-.066f)+.026f*std::sin(7*v+phase))+Y*y+down*z;
    };
    fabricGrid(k.b,nx,ny,point,[&](float u,float v){
        const float seam=std::min({u,1-u,v,1-v});
        V yarn=v<.22f?glm::mix(cloth.tint,sheet.tint,.55f):cloth.tint;
        if(v>.22f&&v<.285f)yarn*=.6f;
        const float thread=.90f+.16f*std::cos(31.416f*u)*std::cos(18.85f*v);
        return yarn*thread*(.51f+.49f*std::min(1.f,seam*18));
    });
}

// Feet cast short contact shadows even in a room lit only by the sky.
void contact(Bench& k,float x,float z,float radius) {
    if(k.level)return;
    const V p{x,.006f,z};
    k.b.tint={.021f,.013f,.009f};
    for(float a:{-1.f,1.f})for(float c:{-1.f,1.f}){
        const V u=radius*(a*c>0?X*a:-Z*c),v=radius*(a*c>0?-Z*c:X*a);
        k.b.stain({p,p+u,p+u+v,p+v},{.77f,0,0,0},glm::normalize(u));
    }
}

void stool(Bench& k, float x, float z, int kind, int hue) {
    static constexpr glm::vec3 colours[] = {{.42f, .07f, .06f}, {.08f, .18f, .36f}, {.09f, .27f, .18f}, {.46f, .30f, .08f}};
    const Stuff s = kind ? timber(hue) : Stuff{Surface::Board, colours[size_t(hue) % 4]};
    const float r = .15f, h = kind ? .43f : .45f, out = kind ? 0.f : .02f;
    k.pad(s, {x - r, h - .03f, z - r}, {x + r, h, z + r}, .012f);
    for (const float a : {-1.f, 1.f})
        for (const float b : {-1.f, 1.f}) {
            contact(k,x+a*(r-.02f+out),z+b*(r-.02f+out),.059f);
            k.rod(s, {x + a * (r - .02f + out), 0, z + b * (r - .02f + out)}, {x + a * (r - .035f), h - .02f, z + b * (r - .035f)}, .02f, 4, false);
        }
}
} // namespace

// Double beds stand with their head against the wall, single ones with their long side.
FurnitureModel bed(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const bool single = m.type == FurnitureType::SingleBed;
    const float w = s.w, d = s.d, h = w * .5f, base = s.look == 2 ? .34f : .30f, top = base + .16f;
    const Stuff frame = s.look == 0 ? timber(s.hue) : s.look == 1 ? iron : panelling(s.hue);
    s.model.holds = s.look == 2;
    s.body(top, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, top, d});
        // The head is at the back of a double bed and at the left end of a single one.
        const auto end = [&](bool head) {
            const float high = head ? s.look == 2 ? .86f : .95f : s.look == 1 ? .62f : base + .08f, t = s.look == 1 ? .03f : .04f;
            const glm::vec3 low = single ? glm::vec3(head ? -h : h - t, 0, 0) : glm::vec3(-h, 0, head ? 0 : d - t);
            const glm::vec3 far = single ? glm::vec3(head ? -h + t : h, high, d) : glm::vec3(h, high, head ? t : d);
            if (s.look != 1) { k.board(frame, low, far); return; }
            // Steel tubes with rails between them.
            const glm::vec3 a(low.x + t * .5f, 0, low.z + t * .5f), z(far.x - t * .5f, 0, far.z - t * .5f), up(0, high, 0);
            k.rod(frame, a, a + up, .016f);
            k.rod(frame, z, z + up, .016f);
            k.rod(frame, a + up, z + up, .016f);
            for (int i = 1; i < 8; ++i) {
                const glm::vec3 p = glm::mix(a, z, float(i) / 8);
                k.rod(frame, p + glm::vec3(0, base, 0), p + up, .006f, 4, false);
            }
        };
        end(true);
        end(false);
        k.board(frame, {-h + .02f, s.look == 2 ? 0.f : base - .1f, .02f}, {h - .02f, base, d - (s.look == 2 && !single ? .05f : .02f)});
        k.pad(sheet, {-h + .035f, base, .035f}, {h - .035f, top, d - .035f}, .03f);
        // A straw mat in the heat, and the quilt pushed to one side of it.
        k.board(mat, {-h + .06f, top, .06f}, {h - .06f, top + .006f, d - .06f}, B::Top | B::Front | B::Back | B::Left | B::Right);
        const Stuff quilt = fabric(s.hue + 1), pillow = fabric(s.hue + 3);
        const V at{0,top,d*.5f};
        const auto across=single?-Z:X,down=single?X:Z;
        const float length=single?w:d;
        for(int i=0;i<(single?1:2);++i){
            const float side=single?0.f:i==0?-.34f:.34f;
            const auto p=at+across*side-down*(length*.5f-.29f-.052f*float(i))+Y*.079f;
            const float skew=i?.073f:-.046f;
            cushion(k,faded(pillow,i?.89f:1.f),p,across*.567f+down*skew,down*.336f-across*(skew*.55f)-Y*.048f,.145f);
        }
        bedding(k,at,across,down,single?d:w,length,quilt,s.hue);
    });
    if (s.look == 2) // Drawers in its base.
        for (const float x : {-h + .06f, .01f}) s.drawer(x, .04f, single ? d : d - .01f, h - .07f, .24f, single ? d - .2f : .6f, faded(frame, 1.05f));
    return std::move(s.model);
}

FurnitureModel sofa(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float w = s.w, d = s.d, h = w * .5f, seat = .42f;
    s.body(seat, [&](Bench& k) {
        k.solid({-h, 0, .02f}, {h, seat, d - .02f});
        k.solid({-h, seat, .02f}, {h, .74f, .2f});
        const Stuff cloth{Surface::Textile, fabric(s.hue).tint};
        if (s.look == 0) { // Carved wood with loose cushions, too hard for anything but the summer.
            const Stuff wood = timber(s.hue);
            k.legs(wood, {-h, 0, .04f}, {h, .36f, d - .03f}, .06f);
            for(float x:{-h+.03f,h-.03f})for(float z:{.07f,d-.06f})contact(k,x,z,.12f);
            k.board(wood, {-h, .3f, .04f}, {h, .36f, d - .03f});
            for (const float x : {-h, h - .06f}) {
                k.board(wood, {x, .36f, d - .1f}, {x + .06f, .6f, d - .04f});
                k.board(wood, {x - .01f, .6f, .04f}, {x + .07f, .635f, d - .01f});
            }
            k.board(wood, {-h, .36f, .04f}, {-h + .06f, .88f, .1f});
            k.board(wood, {h - .06f, .36f, .04f}, {h, .88f, .1f});
            k.board(wood, {-h, .82f, .04f}, {h, .9f, .1f});
            k.board(wood, {-h + .06f, .42f, .045f}, {h - .06f, .47f, .09f});
            const int slats = 14;
            for (int i = 0; i < slats; ++i) {
                const float x = -h + .1f + (w - .2f) * float(i) / float(slats - 1);
                k.board(wood, {x - .018f, .47f, .055f}, {x + .018f, .82f, .08f}, B::Front | B::Back | B::Left | B::Right);
            }
            for (int i = 0; i < 3; ++i) {
                const float x = -h + .08f + (w - .16f) / 3 * float(i), wide = (w - .16f) / 3 - .01f;
                k.pad(faded(cloth, i == 1 ? .85f : 1.f), {x, .36f, .12f}, {x + wide, .43f, d - .06f}, .025f);
            }
            const float side=s.hue%2?-1.f:1.f;
            cushion(k,fabric(s.hue+1),{side*(h-.338f),.613f,.237f},X*.391f+Y*(side*.068f),
                    -Y*.378f+Z*.158f+X*(side*.052f),.171f);
            return;
        }
        // Upholstered: cloth, or imitation leather that has begun to flake.
        const Stuff cover = s.look == 1 ? cloth : Stuff{Surface::Cloth, s.hue % 2 ? glm::vec3(.12f, .075f, .05f) : glm::vec3(.36f, .31f, .23f)};
        const float arm = s.look == 1 ? .17f : .2f, wide = (w - 2 * arm) * .5f;
        k.board(dark, {-h + .05f, 0, .08f}, {h - .05f, .07f, d - .1f});
        k.pad(cover, {-h + .02f, .06f, .03f}, {h - .02f, .27f, d - .05f}, .03f);
        k.pad(faded(cover, .92f), {-h + .02f, .2f, .02f}, {h - .02f, .8f, .22f}, .06f);
        for (const float x : {-h, h - arm}) k.pad(cover, {x, .06f, .03f}, {x + arm, .6f, d - .03f}, .06f);
        for (const float x : {-wide, 0.f}) {
            k.pad(faded(cover, 1.06f), {x + .004f, .26f, .2f}, {x + wide - .004f, .44f, d}, .05f);
            if(!k.level){
                const Stuff piping=faded(cover,.71f);
                for(float y:{.307f,.394f}){
                    const V a{x+.054f,y,d+.001f},z{x+wide-.054f,y,d+.001f};
                    k.rod(piping,a,z,.0036f,5,false);
                    k.rod(piping,a,a-V(.047f,0,.047f),.0036f,5,false);
                    k.rod(piping,z,z+V(.047f,0,-.047f),.0036f,5,false);
                }
            }
            cushion(k,faded(cover,x<0?1.f:.94f),{x+.5f*wide,.621f,.247f},X*(wide-.008f),-Y*.434f+Z*.081f,.201f,true);
        }
        if (s.look == 1) cushion(k,fabric(s.hue+2),{wide-.27f,.614f,.419f},X*.407f+Y*.098f,-Y*.365f+Z*.136f+X*.081f,.187f);
        else k.pad(sheet, {-wide + .05f, .44f, .24f}, {-.1f, .452f, d - .02f}, .006f); // A towel over the worst of it.
        for(float x:{-h+.112f,h-.112f})contact(k,x,d-.114f,.231f);
    });
    return std::move(s.model);
}

FurnitureModel table(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float w = s.w, d = s.d, h = w * .5f, top = .75f, mid = d * .5f;
    s.body(top, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, top, d});
        if (s.look == 0) { // Folding legs and a plastic cloth over a board that has swollen.
            k.board(panelling(1), {-h + .01f, top - .03f, .01f}, {h - .01f, top - .003f, d - .01f});
            k.board(fabric(s.hue), {-h, top - .003f, 0}, {h, top, d}, B::Top | B::Bottom);
            for (const float x : {-1.f, 1.f}) {
                k.board(fabric(s.hue), {x < 0 ? -h : h - .003f, top - .14f, 0}, {x < 0 ? -h + .003f : h, top, d});
                for (const float z : {.1f, d - .1f}) k.rod(metal, {x * (h - .12f), 0, z}, {x * (h - .34f), top - .03f, d - z}, .013f);
                k.rod(metal, {x * (h - .12f), .02f, .1f}, {x * (h - .12f), .02f, d - .1f}, .012f);
            }
            for (const float z : {-1.f, 1.f}) k.board(fabric(s.hue), {-h, top - .14f, z < 0 ? 0 : d - .003f}, {h, top, z < 0 ? .003f : d});
        } else if (s.look == 1) { // Square and solid, older than its owners.
            const Stuff wood = timber(s.hue);
            k.legs(wood, {-h + .03f, 0, .03f}, {h - .03f, top - .035f, d - .03f}, .06f);
            k.board(wood, {-h + .05f, top - .13f, .05f}, {h - .05f, top - .035f, d - .05f}, B::Front | B::Back | B::Left | B::Right);
            k.board(wood, {-h, top - .035f, 0}, {h, top, d});
            for (const float z : {.045f, d - .075f}) k.board(wood, {-h + .09f, .14f, z}, {h - .09f, .18f, z + .03f});
        } else { // Glass over a lace cloth, on steel.
            for (const float x : {-h + .08f, h - .08f})
                for (const float z : {.08f, d - .08f}) k.rod(metal, {x, 0, z}, {x, top - .012f, z}, .025f, 10);
            for (const float z : {.08f, d - .08f}) k.rod(metal, {-h + .08f, top - .06f, z}, {h - .08f, top - .06f, z}, .012f, 6, false);
            k.board(dark, {-h, top - .012f, 0}, {h, top, d});
            k.board(sheet, {-.3f, top, mid - .2f}, {.3f, top + .002f, mid + .2f}, B::Top);
        }
        // Four stools pushed in under it.
        for (const float x : {-w * .2f, w * .2f})
            for (const float z : {.19f, d - .19f}) stool(k, x, z, s.look == 1, x * (z - mid) > 0 ? s.hue : s.hue + s.look % 2);
        // An enamel flask with a loop handle, metal foot and screw cap.
        const glm::vec3 at{.12f, top + .002f, mid - .06f};
        const Stuff casing{Surface::Board, s.hue % 2 ? glm::vec3(.40f, .07f, .08f) : glm::vec3(.10f, .30f, .24f)};
        const Stuff trim{Surface::Board, {.065f, .046f, .032f}};
        const glm::vec2 flask[] = {{.055f, 0}, {.061f, .02f}, {.061f, .226f}, {.058f, .247f}, {.048f, .261f}, {.036f, .272f}, {.036f, .29f}, {0, .29f}};
        const glm::vec2 cap[] = {{.038f, .278f}, {.041f, .282f}, {.041f, .322f}, {.037f, .329f}, {0, .329f}};
        if (s.look == 1 || s.hue == 3) {
            // A squat clay pot, with a curved spout and a fitted lid.
            const Stuff clay{Surface::Ceramic,{.36f,.109f,.048f}};
            const glm::vec2 pot[] = {{.046f,0},{.05f,.009f},{.079f,.031f},{.082f,.052f},{.071f,.074f},
                                      {.046f,.088f},{.048f,.095f},{.04f,.095f},{0,.09f}};
            const glm::vec2 lid[] = {{.05f,.096f},{.044f,.104f},{.011f,.112f},{.014f,.122f},{.01f,.127f},{0,.127f}};
            k.turned(clay,at,pot,20);
            k.turned(clay,at,lid,18);
            k.rod(clay,at+glm::vec3(-.059f,.041f,0),at+glm::vec3(-.107f,.065f,0),.017f,10);
            k.rod(clay,at+glm::vec3(-.101f,.06f,0),at+glm::vec3(-.131f,.1f,0),.012f,10);
            const glm::vec3 loop[]={{.059f,.072f,0},{.099f,.089f,0},{.12f,.078f,0},{.118f,.056f,0},{.069f,.027f,0}};
            for(int i=0;i<4;++i)k.rod(clay,at+loop[i],at+loop[i+1],.008f,7);
        } else {
            k.turned(casing, at, flask, 18);
            k.turned(s.hue < 2 ? metal : trim, at, cap, 16);
            k.rod(trim, at + glm::vec3(.052f,.237f,0), at + glm::vec3(.091f,.226f,0), .011f);
            k.rod(trim, at + glm::vec3(.091f,.226f,0), at + glm::vec3(.097f,.117f,0), .011f);
            k.rod(trim, at + glm::vec3(.097f,.117f,0), at + glm::vec3(.054f,.098f,0), .011f);
            if (!k.level) for (float y : {.014f, .204f, .222f}) {
                const glm::vec2 band[] = {{.062f, y}, {.062f, y + (y < .02f ? .013f : .005f)}};
                k.turned(metal, at, band, 18);
            }
        }
        const glm::vec2 cup[] = {{.02f, 0}, {.03f, .005f}, {.036f, .05f}, {.033f, .05f}, {.026f, .008f}, {0, .006f}};
        for (int i = 0; i < 2 + s.hue % 2; ++i) k.turned(china, {-.1f + .11f * float(i), top, mid + .12f + .03f * float(i % 2)}, cup, 10);
    });
    return std::move(s.model);
}

FurnitureModel basin(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float d = s.d - .04f, half = std::min(.27f, s.w * .5f), top = .82f;
    const bool cupboard = s.look == 1, hung = !m.window;
    const Stuff board = panelling(s.hue + 2);
    s.model.holds = cupboard || hung;
    s.body(top, [&](Bench& k) {
        k.solid({-half, 0, 0}, {half, top, d});
        // The bowl: an oval turned up from the outside over the rim and down again.
        const float mid = d * .53f, r = half - .015f;
        const glm::vec2 oval(1, (d - .05f) * .5f / r);
        const glm::vec2 bowl[] = {{.05f, -.17f}, {r * .62f, -.13f}, {r * .93f, -.045f}, {r, -.012f}, {r * .985f, 0}, {r * .84f, 0}, {r * .78f, -.02f}, {r * .55f, -.105f}, {.03f, -.13f}, {0, -.13f}};
        k.turned(china, {0, top, mid}, bowl, 24, oval);
        k.pad(china, {-half, top - .07f, 0}, {half, top + .012f, .13f}, .02f);
        if (cupboard) {
            k.carcass(board, {-half, .06f, 0}, {half, top - .06f, d - T}, T, false);
            k.board(faded(board, .7f), {-half + .02f, 0, .02f}, {half - .02f, .06f, d - .06f});
            k.top(china, {-half, top - .06f, 0}, {half, top - .012f, d}, {-r * .75f, mid - r * oval.y * .75f}, {r * .75f, mid + r * oval.y * .75f});
        } else if (s.look == 0) {
            const glm::vec2 foot[] = {{.12f, 0}, {.115f, .04f}, {.075f, .2f}, {.075f, .5f}, {.11f, top - .15f}};
            k.turned(china, {0, 0, mid - .03f}, foot, 16);
        } else { // On brackets, with a bucket under the leak.
            for (const float x : {-half + .06f, half - .06f}) k.board(iron, {x - .01f, top - .16f, 0}, {x + .01f, top - .13f, d * .7f});
            k.rod(white, {0, .3f, mid}, {0, top - .16f, mid}, .02f, 8, false);
            const glm::vec2 bucket[] = {{.1f, 0}, {.135f, .24f}, {.13f, .24f}, {.095f, .01f}, {0, .01f}};
            k.turned({Surface::Board, s.hue % 2 ? glm::vec3(.09f, .2f, .37f) : glm::vec3(.42f, .09f, .07f)}, {0, 0, mid}, bucket, 16);
        }
        // Tap, tooth mugs, and the mirror on the wall.
        k.rod(metal, {0, top, .06f}, {0, top + .11f, .06f}, .014f);
        k.rod(metal, {0, top + .1f, .055f}, {0, top + .085f, .17f}, .011f);
        const glm::vec2 mug[] = {{.03f, 0}, {.034f, .085f}, {.031f, .085f}, {.027f, .006f}, {0, .006f}};
        for (int i = 0; i < 1 + s.hue % 3; ++i) k.turned({Surface::Board, fabric(s.hue + i).tint * 1.4f}, {half - .05f - .08f * float(i), top + .012f, .06f}, mug, 10);
        if (hung) k.carcass(white, {-half, 1.25f, 0}, {half, 1.8f, .12f - T}, .012f), k.board(white, {-half + .012f, 1.52f, .01f}, {half - .012f, 1.53f, .1f});
    }, hung);
    if (cupboard) s.doors(-half, .06f, d, 2 * half, top - .125f, 2, Front::Flat, board);
    if (hung) s.doors(-half, 1.25f, .12f, 2 * half, .55f, 1 + s.hue % 2, Front::Mirror, white);
    return std::move(s.model);
}

FurnitureModel toilet(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float h = std::min(s.w * .5f, .19f), d = s.d;
    if (s.look == 1) { // A squatting pan in a tiled step, its cistern on a pipe above.
        const float step = .16f, half = s.w * .5f;
        s.body(step, [&](Bench& k) {
            k.solid({-half, 0, 0}, {half, step, d});
            const Stuff tile{Surface::Tile, {.95f, .95f, .95f}};
            k.top(tile, {-half, 0, 0}, {half, step, d}, {-.095f, .16f}, {.095f, d - .08f});
            k.pad(china, {-.125f, step, .13f}, {-.095f, step + .015f, d - .05f}, .007f);
            k.pad(china, {.095f, step, .13f}, {.125f, step + .015f, d - .05f}, .007f);
            k.pad(china, {-.125f, step, .12f}, {.125f, step + .015f, .16f}, .007f);
            k.pad(china, {-.125f, step, d - .08f}, {.125f, step + .06f, d - .045f}, .014f);
            k.board(china, {-.095f, step - .09f, .16f}, {.095f, step - .085f, d - .08f}, B::Top);
            k.board(dark, {-.04f, step - .085f, .18f}, {.04f, step - .08f, .26f}, B::Top);
            k.pad(white, {-.17f, .95f, .01f}, {.17f, 1.25f, .13f}, .02f);
            k.rod(white, {0, step, .05f}, {0, .95f, .05f}, .018f, 8, false);
        });
        return std::move(s.model);
    }
    const float seat = .41f, back = s.look == 0 ? .19f : .22f, high = s.look == 0 ? .78f : .68f;
    s.body(seat, [&](Bench& k) {
        k.solid({-h, 0, 0}, {h, seat, d});
        k.solid({-h, seat, 0}, {h, high, back});
        const float mid = back + (d - back) * .5f, r = h - .005f;
        const glm::vec2 oval(1, (d - back) * .5f / r + .06f);
        const glm::vec2 bowl[] = {{r * .62f, 0}, {r * .6f, .05f}, {r * .58f, .16f}, {r * .85f, .3f}, {r, .375f}, {r, .4f}, {r * .7f, .4f}, {r * .6f, .3f}, {r * .25f, .2f}, {0, .19f}};
        k.turned(china, {0, 0, mid}, bowl, 22, oval);
        k.pad(china, {-h, s.look == 0 ? .36f : 0.f, .01f}, {h, high - .035f, back}, .03f);
        k.pad(china, {-h - .006f, high - .035f, .004f}, {h + .006f, high, back + .008f}, .014f);
        k.rod(metal, {0, high, back * .5f}, {0, high + .008f, back * .5f}, .02f, 10);
        const Stuff lid = s.hue == 3 ? Stuff{Surface::Board, {.40f, .24f, .22f}} : white;
        if (s.hue % 2) { // Up: against the cistern.
            const glm::vec2 cover[] = {{r, .4f}, {r, .418f}, {r * .68f, .418f}, {r * .68f, .4f}};
            k.turned(lid, {0, 0, mid}, cover, 22, oval);
            k.pad(lid, {-r, seat + .02f, back + .005f}, {r, seat + .4f, back + .03f}, .012f);
        } else {
            const glm::vec2 cover[] = {{r, .4f}, {r * 1.01f, .425f}, {r * .9f, .438f}, {0, .442f}};
            k.turned(lid, {0, 0, mid}, cover, 22, oval);
        }
    });
    return std::move(s.model);
}

FurnitureModel shower(Library& library, const FurnitureMake& m) {
    Workshop s(library, m, 3, 4);
    const float h = s.w * .5f, d = s.d;
    const bool heater = !m.window;
    // Nothing here stops anyone from stepping in.
    s.body(0, [&](Bench& k) {
        const Stuff tile{Surface::Tile, {.9f, .9f, .9f}};
        k.board(tile, {-h, 0, d - .05f}, {h, .06f, d});
        k.board(iron, {-.06f, .001f, .1f}, {.06f, .004f, .22f}, B::Top);
        const float x = -.12f;
        k.rod(metal, {x, .95f, .035f}, {x, 2.0f, .035f}, .01f);
        k.rod(metal, {x - .08f, .98f, .04f}, {x + .08f, .98f, .04f}, .022f, 10);
        const glm::vec2 rose[] = {{.0f, 0}, {.045f, 0}, {.05f, .012f}, {.014f, .035f}, {0, .035f}};
        k.rod(metal, {x, 1.9f, .035f}, {x, 1.98f, .17f}, .009f);
        k.turned(metal, {x, 1.95f, .19f}, rose, 14);
        k.board(white, {-h + .06f, 1.12f, 0}, {-h + .3f, 1.13f, .1f}); // A shelf with bottles.
        for (int i = 0; i < 2 + s.hue % 2; ++i) {
            const glm::vec2 bottle[] = {{.026f, 0}, {.028f, .13f}, {.012f, .15f}, {.012f, .175f}, {0, .175f}};
            k.turned({Surface::Board, fabric(s.hue + i).tint * 1.3f}, {-h + .1f + .07f * float(i), 1.13f, .05f}, bottle, 8);
        }
        if (heater) {
            if (s.look == 0) { // A drum for the night's hot water.
                k.rod(white, {-.02f, 2.12f, .24f}, {h - .04f, 2.12f, .24f}, .19f, 18);
                for (const float p : {.1f, .22f}) k.rod(metal, {p, 1.3f, .04f}, {p, 1.95f, .1f}, .008f, 6, false);
            } else { // Gas, lit when the water runs.
                k.pad(white, {.05f, 1.4f, .01f}, {.38f, 1.98f, .16f}, .015f);
                k.board(dark, {.12f, 1.47f, .16f}, {.31f, 1.53f, .162f});
                k.rod(metal, {.21f, 1.98f, .08f}, {.21f, 2.4f, .08f}, .04f, 10, false);
            }
        }
        if (s.look == 2) { // One pane of glass in a frame.
            for (const float p : {-h, 0.f}) k.board(metal, {p, .06f, d - .04f}, {p + .025f, 1.9f, d - .015f});
            for (const float y : {.06f, 1.875f}) k.board(metal, {-h + .025f, y, d - .04f}, {0, y + .025f, d - .015f});
            k.b.tint = glm::vec3(1);
            k.b.quad(Surface::Glass, {-h + .025f, .085f, d - .027f}, {1, 0, 0}, {0, 1, 0}, h - .025f, 1.79f);
        } else { // A curtain, drawn aside.
            k.rod(metal, {-h, 1.92f, d - .03f}, {h, 1.92f, d - .03f}, .01f);
            const Stuff curtain = fabric(s.hue);
            const int folds = k.level ? 1 : 9;
            for (int i = 0; i < folds; ++i) {
                const float a = -h + .02f + .3f * float(i) / float(folds), z = d - .03f + (i % 2 ? .018f : -.018f);
                k.board({curtain.surface, curtain.tint * (i % 2 ? 1.5f : 1.35f)}, {a, .12f, z - .004f}, {a + .3f / float(folds) + .004f, 1.91f, z + .004f});
            }
        }
    }, heater);
    return std::move(s.model);
}

} // namespace be::building::kit
