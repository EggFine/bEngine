#include "TownStart.hpp"
#include "Core/File.hpp"
#include <charconv>
#include <csignal>
#include <iostream>

namespace {
namespace fs=std::filesystem;
using namespace be;
volatile std::sig_atomic_t stopped=0;
void stop(int) {stopped=1;}
unsigned number(std::string_view s,unsigned max) {
    unsigned v{};
    auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),v);
    if(ec!=std::errc{} || end!=s.data()+s.size() || v>max) throw std::runtime_error("Invalid number");
    return v;
}
}
int main(int argc,char** argv) try {
    play::ServerOptions options;
    options.port=31230;
    unsigned ticks=0;
    bool compact=false;
    fs::path head;
    for(int i=1;i<argc;++i) {
        std::string_view a=argv[i];
        if(a=="--lan") options.local=false;
        else if(a=="--compact") compact=true;
        else if(a=="--ticks" && i+1<argc) ticks=number(argv[++i],1000000000);
        else if(a=="--port" && i+1<argc) options.port=static_cast<unsigned short>(number(argv[++i],65535));
        else if(a=="--save" && i+1<argc) head=fs::absolute(fromUtf8(argv[++i]));
        else throw std::invalid_argument("Usage: bEngineServer [--port N] [--lan] [--ticks N] [--save file] [--compact]");
    }
    std::signal(SIGINT,stop);std::signal(SIGTERM,stop);
    std::unique_ptr<ledger::Ledger> book;
    play::Population population;
    bool restored=false;
    if(!head.empty()) {
        fs::create_directories(head.parent_path());
        ledger::Table table;
        table.folder="server-town";
        table.origin=worldOrigin(town::seed);
        if(fs::exists(head)) {
            auto data=readFile(head,64u<<20);
            auto parsed=ledger::Table::find(data);
            if(!parsed || parsed->origin!=table.origin || !data.starts_with(parsed->text())) throw std::runtime_error("Wrong server save");
            table=*parsed;
            population=play::Population::load(data.substr(table.text().size()));
            restored=true;
        }
        book=std::make_unique<ledger::Ledger>(head.parent_path(),table,std::vector{head});
    }
    WorldRuntime world(town::options(compact),nullptr,book.get());
    options.spawn=town::prepare(world).feet;
    if(!restored) {
        for(auto& [key,d]:world.town().districts()) for(auto& node:d->nodes) {
            if(node.area!=play::Area::Entry || population.people.size()>=24) continue;
            play::Citizen c;
            c.actor.id=population.people.size()+1;
            c.actor.feet=c.home=node.position;
            c.work=options.spawn;
            population.people.push_back(std::move(c));
        }
    }
    play::Server server(world,options);
    server.population()=std::move(population);
    std::cout<<"bEngine server "<<(options.local?"127.0.0.1":"LAN")<<":"<<server.port()
             <<" tick "<<server.population().time.tick<<" residents "<<server.population().people.size()<<std::endl;
    auto save=[&] {
        if(book && !book->saving()) {
            auto actors=server.population().save();
            world.save(head,[&](const ledger::Table& t){return t.text()+actors;});
        }
    };
    auto notices=[&] {
        if(book) for(auto& n:book->notices()) if(n.kind!=ledger::Notice::Kind::Saved) throw std::runtime_error(n.reason);
    };
    using Timer=std::chrono::steady_clock;
    auto next=Timer::now();
    auto step=std::chrono::duration_cast<Timer::duration>(std::chrono::duration<double>(play::Clock::Step));
    for(uint64_t i=0;!stopped && (!ticks || i<ticks);++i) {
        server.tick();
        if(server.population().time.tick%900==0) save();
        notices();
        next=std::max(next+step,Timer::now()-step*3);
        std::this_thread::sleep_until(next);
    }
    if(book) {
        book->finish();notices();save();book->finish();notices();
    }
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
