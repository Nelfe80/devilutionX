#include "platform/libretro/nelfe_environment_bridge.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main(int argc, char **argv)
{
    namespace fs = std::filesystem;
    assert(argc == 4);
    const fs::path good = fs::absolute(argv[1]);
    const fs::path bad = fs::absolute(argv[2]);
    const fs::path root = fs::absolute(argv[3]);
    assert(fs::create_directory(root));
    fs::create_directory(root / "pack");
    devilution::NelfeEnvironmentBridge bridge;
    NelfeSample sample {};
    assert(!bridge.active() && !bridge.sample(0, 0, 0, 0, sample));
    assert(!bridge.open(root)); // missing library
    const auto library = root / good.filename();
    fs::copy_file(good, library);
    assert(!bridge.open(root)); // package rejected
    std::ofstream(root / "pack" / "mock-ok").put('1');
    assert(bridge.open(root) && bridge.active());
    NelfeWeather weather {};
    weather.wind_mm_s[0] = 3000;
    assert(bridge.setWeather(weather));
    assert(bridge.step(5));
    assert(bridge.sample(1, 0, 0, 0, sample));
    assert(sample.tick == 5 && sample.wind_m_s[0] == 3.f);
    assert(!bridge.sample(-1, 0, 0, 0, sample));
    bridge.close();
    bridge.close();
    assert(!bridge.active());
    fs::copy_file(bad, library, fs::copy_options::overwrite_existing);
    assert(!bridge.open(root) && !bridge.active()); // wrong ABI
    fs::copy_file(good, library, fs::copy_options::overwrite_existing);
    assert(bridge.open(root));
    assert(bridge.sample(1, 0, 0, 0, sample) && sample.tick == 0);
    bridge.close();
    std::ofstream(root / "world.json") << "invalid";
    assert(bridge.open(root) && !bridge.worldActive()); // invalid config: base fallback
    bridge.close();
    std::ofstream(root / "world.json") << "fixture";
    assert(bridge.open(root) && bridge.worldActive());
    assert(bridge.setWeather(weather) && bridge.step(3));
    NelfeWorldSample world {};
    assert(bridge.sampleWorld(1,0,0,0,world) && world.base.tick==3 && world.current_m_s[1]==-1.f);
    assert(bridge.sample(1,0,0,0,sample) && sample.tick==3 && sample.wind_m_s[0]==3.f);
    size_t count=0;
    assert(bridge.copyDebris(nullptr,0,count) && count==1);
    NelfeDebris piece {};
    assert(bridge.copyDebris(&piece,1,count) && piece.tree_id==7 && piece.mode==2);
    bridge.close();
    assert(!bridge.active() && !bridge.worldActive());
    fs::remove_all(root);
    std::cout << "bridge with test-double ABI: PASS\n";
}
