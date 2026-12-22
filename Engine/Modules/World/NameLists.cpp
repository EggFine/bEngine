#include "Modules/World/NameLists.hpp"

#include "Core/Deterministic.hpp"

#include <algorithm>
#include <bit>
#include <initializer_list>

// Every word a name is made of. Change a list and the world is named anew:
// raise StreetscapeVersion. The pools must stay at least as large as the number
// of slots Names.cpp hands out, which the test of the names checks.
namespace be::world::lists {
namespace {

using Words = std::initializer_list<const char*>;

// Every pair of a first and a last word but doubled ones and those that are
// the name of a real city or county.
std::vector<std::string> pairs(Words first, Words last, Words real) {
    std::vector<std::string> out;
    for (const std::string a : first)
        for (const std::string b : last)
            if (a != b && std::ranges::none_of(real, [&](const char* r) { return a + b == r; })) out.push_back(a + b);
    return out;
}

} // namespace

const std::vector<std::string>& cities() {
    static const auto pool = pairs(
        {"榕", "椰", "荔", "葵", "蕉", "桂", "岚", "珩", "潭", "浔", "汀", "湄", "濂", "鹭", "鹤", "雁", "霁", "穗", "棉", "琼", "漓", "沧", "澄", "珑", "瀛", "锦", "瑶", "岑", "槿", "潆"},
        {"州", "江", "海", "港", "城", "阳", "宁", "安", "川", "浦", "陵", "湾", "屿", "洲"},
        {"榕江", "榕城", "椰城", "荔湾", "荔城", "荔浦", "荔江", "葵城", "蕉城", "桂阳", "桂城", "桂江", "桂州", "岚山", "潭州", "浔阳", "浔州", "浔江", "汀州", "汀江", "湄洲", "湄江", "濂江", "鹭江",
         "鹭岛", "鹤城", "鹤山", "雁江", "雁城", "穗城", "棉城", "琼海", "琼州", "琼山", "漓江", "沧州", "沧江", "沧海", "澄海", "澄江", "澄城", "瀛洲", "瀛海", "锦州", "锦江", "锦城", "瑶海", "瑶州", "岑阳"});
    return pool;
}

const std::vector<std::string>& towns() {
    static const auto pool = pairs(
        {"临", "石", "沙", "龙", "清", "白", "青", "大", "新", "古", "长", "横", "东", "南", "西", "北", "高", "平", "永", "太", "福", "德", "仁", "义", "和", "兴", "宝", "金", "银",
         "松", "竹", "梅", "莲", "荷", "鹿", "雁", "云", "雾", "春", "秋", "双", "三", "九", "碧", "翠", "朱", "黄", "麻", "芦", "藤"},
        {"溪", "桥", "水", "口", "圩", "浦", "门", "洲", "山", "河", "湖", "沙", "丰", "兴", "安", "平", "宁", "源", "潭", "滘", "渡", "津", "亭", "关"},
        {"临安", "临平", "临河", "临潭", "临洲", "石门", "石河", "石桥", "沙河", "沙湖", "龙门", "龙山", "龙口", "龙安", "清水", "清河", "清源", "清平", "清丰", "白水", "白河", "白山", "白沙", "青山", "青河",
         "青浦", "大安", "大宁", "大丰", "大兴", "新丰", "新兴", "新安", "新津", "新河", "新平", "新宁", "新源", "古田", "长宁", "长安", "长沙", "长兴", "长丰", "长洲", "长河", "横山", "东山", "东安", "东兴",
         "东宁", "东平", "东源", "东丰", "东河", "东湖", "南山", "南平", "南宁", "南安", "南丰", "南沙", "南湖", "南溪", "南关", "西山", "西安", "西宁", "西平", "西丰", "西湖", "西沙", "西源", "北安", "北宁",
         "北关", "高安", "高平", "平山", "平安", "平湖", "平河", "平水", "平兴", "平源", "永安", "永兴", "永丰", "永宁", "永平", "永河", "太平", "太湖", "太安", "福安", "福山", "福清", "福兴", "德兴", "德安",
         "德平", "和平", "兴安", "兴宁", "兴平", "兴山", "兴源", "宝山", "宝安", "宝丰", "宝兴", "金山", "金湖", "金门", "金沙", "金水", "金平", "金口", "银山", "松溪", "松山", "松潭", "竹溪", "竹山", "云安",
         "云溪", "云山", "双湖", "双桥", "三水", "三河", "三门", "三山", "三沙", "三源", "九门", "黄山", "黄河", "黄浦", "黄平", "黄沙", "麻山", "仁兴"});
    return pool;
}

const std::vector<std::string>& villages() {
    static const auto pool = pairs(
        {"石", "大", "小", "上", "下", "新", "老", "高", "长", "横", "龙", "凤", "鹤", "牛", "马", "羊", "鸡", "鹅", "蛇", "虎", "黄", "白", "青", "红", "乌", "赤", "金", "银", "铁", "竹", "松", "榕",
         "樟", "桂", "荔", "蕉", "梅", "桃", "李", "柑", "莲", "藕", "禾", "谷", "茶", "麻", "沙", "泥", "井", "泉", "陈", "何", "谢", "罗", "邓", "曾", "温", "双", "三", "五", "七", "九", "塔", "灯", "水", "风"},
        {"塘", "岗", "坑", "涌", "埔", "围", "坪", "坡", "岭", "屋", "寨", "洞", "垌", "窝", "角", "尾", "头", "陂", "田", "垭", "坳", "湾", "基", "排", "墩", "冲", "背", "楼", "厦", "朗", "濑", "步",
         "塘尾", "塘头", "塘边", "岗头", "岗下", "坑口", "坑尾", "坑仔", "涌口", "涌尾", "围仔", "围外", "坪上", "坡脚", "岭下", "岭背", "岭头", "屋场", "寨下", "垌心", "田心", "田头", "田寮", "陂头", "陂下",
         "坳背", "坳下", "湾仔", "湾头", "基围", "墩头", "冲尾", "冲口", "楼下", "厦仔", "朗下", "濑尾", "步头"},
        {"石岗", "龙岗", "黄埔", "黄陂", "大田", "大埔", "上角", "水头", "马湾"});
    return pool;
}

const std::vector<std::string>& avenues() {
    static const std::vector<std::string> pool{
        "人民", "解放", "建设", "和平", "新华", "文明", "胜利", "团结", "友谊", "光明", "前进", "红旗", "东风", "朝阳", "迎宾", "环城", "振兴", "富民", "工业", "科技", "体育", "文化",
        "教育", "青年", "劳动", "民主", "幸福", "南湖", "北湖", "江滨", "滨河", "沿江", "龙腾", "凤翔", "鹏程", "锦绣", "世纪", "开发", "创业", "兴业", "港口", "站前", "金融", "商业",
        "中心", "公园", "花园", "桃园", "竹园", "梅园", "荔园", "榕荫", "椰林", "木棉", "金桂", "银杏", "玉兰", "紫荆", "白兰", "杜鹃", "海棠", "芙蓉", "凤凰", "水仙"};
    return pool;
}

const std::vector<std::string>& streets() {
    static const auto pool = pairs(
        {"永", "福", "德", "仁", "义", "和", "兴", "安", "康", "宁", "平", "泰", "祥", "瑞", "丰", "裕", "隆", "盛", "荣", "华", "光", "明", "文", "武", "学", "敬", "同", "群", "惠", "迎", "朝", "新",
         "顺", "利", "富", "贵", "通", "达", "春", "秋"},
        {"安", "兴", "和", "福", "昌", "平", "华", "德", "康", "宁", "泰", "庆", "隆", "贤", "善", "民"}, {});
    return pool;
}

const std::vector<std::string>& quays() {
    static const std::vector<std::string> pool{"滨江", "沿河", "堤边", "江堤", "河滨", "临水", "水边", "河堤"};
    return pool;
}

const std::vector<std::string>& surnames() {
    static const std::vector<std::string> pool{"陈", "李", "黄", "林", "梁", "何", "谢", "罗", "邓", "曾", "温", "叶", "钟", "刘", "张", "吴", "周", "郑", "冯", "麦", "关", "莫", "卢", "苏", "廖", "邱", "赖", "彭", "许", "潘", "区", "简"};
    return pool;
}

const std::vector<std::string>& temples() {
    static const std::vector<std::string> pool{"天后宫", "关帝庙", "龙王庙", "北帝庙", "观音庙", "文昌庙", "城隍庙", "洪圣庙", "华光庙", "三王庙"};
    return pool;
}

const std::vector<std::string>& shopNames() {
    static const std::vector<std::string> pool{
        "兴记", "发记", "强记", "明记", "珍记", "财记", "胜记", "荣记", "祥记", "昌记", "阿强", "阿明", "阿珍", "阿英", "肥仔", "老友记", "陈记", "李记", "黄记", "林记", "梁记", "何记", "恒发", "永兴",
        "广利", "万家", "好运来", "顺发", "金城", "新时代", "百姓", "鸿运", "和兴", "同心", "丽人", "小燕", "南方", "东方", "大众", "便民", "家家", "福满", "利民", "合记"};
    return pool;
}

const std::vector<std::string>& trades() {
    static const std::vector<std::string> pool{
        "茶餐厅", "肠粉", "云吞面", "烧腊", "糖水", "凉茶", "大排档", "饼家", "士多", "便利店", "粮油", "水果", "海味", "药房", "诊所", "五金", "电器", "维修", "单车行", "摩托车行", "布行", "裁缝", "鞋店", "服装",
        "理发", "发廊", "照相馆", "文具", "书店", "手机", "眼镜", "钟表", "家具", "建材", "旅店", "麻将馆", "网吧", "香烛", "茶叶", "烟酒"};
    return pool;
}

const std::vector<std::string>& works() {
    static const std::vector<std::string> pool{"塑料厂", "制衣厂", "电子厂", "五金厂", "玩具厂", "家具厂", "纸品厂", "陶瓷厂", "食品厂", "鞋厂", "灯饰厂", "印刷厂", "水泥厂", "机械厂", "化工厂", "饲料厂"};
    return pool;
}

size_t shuffled(uint64_t seed, size_t slot, size_t size) {
    // A Feistel network permutes the next even power of two; steps outside the
    // pool walk on until they are back inside.
    const int half = std::max(1, (int(std::bit_width(size - 1)) + 1) / 2);
    const uint64_t mask = (uint64_t(1) << half) - 1;
    uint64_t v = slot % size;
    do {
        uint64_t left = v >> half, right = v & mask;
        for (uint64_t round = 0; round < 4; ++round) {
            const uint64_t next = left ^ (det::child(det::child(seed, round), right) & mask);
            left = right, right = next;
        }
        v = left << half | right;
    } while (v >= size);
    return size_t(v);
}

std::string numeral(int n) {
    static constexpr const char* digits[10] = {"", "一", "二", "三", "四", "五", "六", "七", "八", "九"};
    if (n >= 100) {
        const int rest = n % 100;
        return std::string(digits[n / 100 % 10]) + "百" + (rest == 0 ? "" : rest < 10 ? "零" : rest < 20 ? "一" : "") + (rest ? numeral(rest) : "");
    }
    if (n < 10) return digits[n];
    return std::string(n < 20 ? "" : digits[n / 10 % 10]) + "十" + digits[n % 10];
}

} // namespace be::world::lists
