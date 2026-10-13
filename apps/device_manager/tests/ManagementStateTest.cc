#include "ManagementState.h"
#include "BaselineLoader.h"
#include <cstdlib>
#include <iostream>
#include <thread>
#define CHECK(x) do {if(!(x)){std::cerr<<"failed line "<<__LINE__<<": "<<#x<<std::endl;std::exit(1);}}while(0)
int main(){
    ExpectedNetworkConfig b;b.deviceId="test";b.dnsServers={"192.0.2.1","2001:db8::1"};
    ManagementState state({{"test",b}},2);
    state.registered("test","connection-1");
    CHECK(state.json().find("waiting_snapshot")!=std::string::npos);
    CHECK(state.json().find("\"status\":null")!=std::string::npos);
    DeviceConfigSnapshotState config;config.valid=true;config.receivedAt=Timestamp::now();config.snapshot.dnsServers=b.dnsServers;
    CHECK(state.config("test","connection-1",config).differences.empty());
    CHECK(state.json().find("consistent")!=std::string::npos);
    std::string error;
    CHECK(state.updateDns("test",{"2001:db8::1","192.0.2.1"},&error));
    CHECK(state.json().find("drift")!=std::string::npos);
    CHECK(!state.updateDns("test",{"bad"},&error));
    CHECK(state.json().find("drift")!=std::string::npos);
    CHECK(!state.updateDns("missing",{},&error));
    CHECK(!state.updateDns("test",std::vector<std::string>(9,"192.0.2.1"),&error));
    CHECK(!state.updateDns("test",{std::string("127.0.0.1\0bad",13)},&error));
    CHECK(state.updateDns("test",b.dnsServers,&error));
    CHECK(state.config("test","connection-1",config).differences.empty());
    DeviceStatusSnapshot status;status.valid=true;status.cpuUsage=12.3;status.reportedAt=Timestamp::now();
    state.status("test","connection-1",status);
    state.disconnected("test","connection-1");
    CHECK(state.json().find("\"online\":false")!=std::string::npos);
    CHECK(state.json().find("12.3")!=std::string::npos);
    state.registered("test","connection-2");
    state.disconnected("test","connection-1");
    state.status("test","connection-1",status);
    CHECK(state.json().find("\"online\":true")!=std::string::npos);
    CHECK(state.json().find("\"status\":null")!=std::string::npos);
    state.disconnected("test","connection-2");
    for(auto id:{"second","third"}){state.registered(id,id);state.disconnected(id,id);}
    CHECK(state.json().find("\"device_id\":\"test\"")==std::string::npos);
    state.registered("test","live");
    std::thread writer([&](){for(int i=0;i<1000;++i){state.config("test","live",config);state.status("test","live",status);}});
    std::thread editor([&](){std::string e;for(int i=0;i<1000;++i)CHECK(state.updateDns("test",i%2?b.dnsServers:std::vector<std::string>(),&e));});
    for(int i=0;i<1000;++i)CHECK(state.json().find("\"device_id\":\"test\"")!=std::string::npos);
    writer.join();editor.join();
    CHECK(jsonString("a\"\n\\")=="\"a\\\"\\u000a\\\\\"");
    CHECK(jsonString("中文")=="\"中文\"");
    CHECK(jsonString(std::string(1,char(0xff)))=="\"\\ufffd\"");
    std::cout<<"Management state: lifecycle, bounded retention, ordered DNS, validation, concurrent updates, JSON passed\n";
}
