#include "ManagementState.h"
#include "BaselineLoader.h"
#include <iomanip>
#include <sstream>
#include <locale>

std::string jsonString(const std::string &value) {
    std::ostringstream out;
    out << '"';
    for (size_t i=0;i<value.size();++i) {
        unsigned char c=value[i];
        if (c == '"' || c == '\\') out << '\\' << c;
        else if (c < 32) out << "\\u00" << std::hex << std::setw(2) << std::setfill('0') << int(c);
        else if (c < 128) out << c;
        else {
            size_t n=c>=0xc2&&c<=0xdf?2:c>=0xe0&&c<=0xef?3:c>=0xf0&&c<=0xf4?4:0;
            unsigned code=n?c & (0x7f >> n):0;
            bool valid=n && i+n<=value.size();
            for(size_t j=1;valid&&j<n;++j) {
                unsigned char next=value[i+j];
                valid=(next&0xc0)==0x80; code=(code<<6)|(next&0x3f);
            }
            valid=valid && code >= (n==2?0x80:n==3?0x800:0x10000) &&
                  code<=0x10ffff && !(code>=0xd800&&code<=0xdfff);
            if(valid){out << value.substr(i,n);i+=n-1;} else out << "\\ufffd";
        }
    }
    out << '"';
    return out.str();
}
namespace {
std::string strings(const std::vector<std::string> &values) {
    std::string out = "[";
    for (size_t i=0; i<values.size(); ++i) {
        if (i) out += ',';
        out += jsonString(values[i]);
    }
    return out + ']';
}
}
ManagementState::ManagementState(const ExpectedNetworkConfigMap &baselines, size_t limit)
    : baselines_(baselines), offlineLimit_(limit) {}
void ManagementState::registered(const std::string &id, const std::string &connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    offlineOrder_.remove(id);
    // A new connection waits for fresh values; do not label an old session's data live.
    ManagedDevice &d = devices_[id];
    d = ManagedDevice(); d.id=id; d.connectionName=connection; d.online=true;
    d.lastSeen=Timestamp::now().toString();
}
void ManagementState::disconnected(const std::string &id, const std::string &connection) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=devices_.find(id);
    if (it==devices_.end() || it->second.connectionName!=connection || !it->second.online) return;
    it->second.online=false;
    it->second.connectionName.clear();
    offlineOrder_.push_back(id);
    while (offlineOrder_.size()>offlineLimit_) {
        devices_.erase(offlineOrder_.front()); offlineOrder_.pop_front();
    }
}
void ManagementState::heartbeat(const std::string &id, const std::string &connection, Timestamp time) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=devices_.find(id);
    if (it!=devices_.end() && it->second.connectionName==connection)
        it->second.lastSeen=time.toString();
}
void ManagementState::status(const std::string &id, const std::string &connection,
                             const DeviceStatusSnapshot &value) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=devices_.find(id);
    if (it!=devices_.end() && it->second.connectionName==connection) {
        it->second.status=value; it->second.lastSeen=value.reportedAt.toString();
    }
}
ConfigDiagnosis ManagementState::config(const std::string &id, const std::string &connection,
                                        const DeviceConfigSnapshotState &value) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=devices_.find(id);
    if (it!=devices_.end() && it->second.connectionName==connection) {
        it->second.config=value; it->second.lastSeen=value.receivedAt.toString();
    }
    ConfigDiagnosis result;
    auto baseline=baselines_.find(id);
    result.hasBaseline=baseline!=baselines_.end();
    if (result.hasBaseline) result.differences=compare(baseline->second, value.snapshot);
    return result;
}
bool ManagementState::updateDns(const std::string &id, const std::vector<std::string> &dns,
                                std::string *error) {
    if (!BaselineLoader::validateDns(dns,error)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    auto it=baselines_.find(id);
    if (it==baselines_.end()) { *error="该设备未配置基线，不能编辑预期 DNS"; return false; }
    it->second.dnsServers=dns;
    // json() compares against the latest snapshot under this same mutex: no stale cache.
    return true;
}
std::string ManagementState::json() const {
    std::map<std::string, ManagedDevice> devices;
    ExpectedNetworkConfigMap baselines;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        devices=devices_; baselines=baselines_;
    }
    std::ostringstream out; out.imbue(std::locale::classic()); out << std::setprecision(12);
    out << "{\"offline_limit\":" << offlineLimit_ << ",\"devices\":[";
    bool first=true;
    for (const auto &entry:devices) {
        const auto &d=entry.second;
        if (!first) out << ',';
        first=false;
        auto b=baselines.find(d.id);
        bool has=b!=baselines.end();
        std::vector<ConfigDifference> diff;
        if (has && d.config.valid) diff=compare(b->second,d.config.snapshot);
        std::string diagnosis=!has?"no_baseline":!d.config.valid?"waiting_snapshot":diff.empty()?"consistent":"drift";
        out << "{\"device_id\":" << jsonString(d.id) << ",\"online\":" << (d.online?"true":"false")
            << ",\"last_seen\":" << jsonString(d.lastSeen) << ",\"diagnosis\":" << jsonString(diagnosis)
            << ",\"expected_dns\":" << (has?strings(b->second.dnsServers):"null") << ",\"status\":";
        if (!d.status.valid) out << "null";
        else { const auto &s=d.status;
            out << "{\"cpu\":" << s.cpuUsage << ",\"memory\":" << s.memoryUsage << ",\"disk\":" << s.diskUsage
                << ",\"temperature\":" << s.temperature << ",\"uptime_seconds\":" << s.uptimeSeconds
                << ",\"received_at\":" << jsonString(s.reportedAt.toString()) << '}';
        }
        out << ",\"config\":";
        if (!d.config.valid) out << "null";
        else { const auto &c=d.config.snapshot;
            out << "{\"hostname\":" << jsonString(c.hostname) << ",\"default_route_dev\":" << jsonString(c.defaultRouteDev)
                << ",\"default_route_via\":" << jsonString(c.defaultRouteVia) << ",\"dns\":" << strings(c.dnsServers)
                << ",\"received_at\":" << jsonString(d.config.receivedAt.toString())
                << ",\"collected_at_epoch_seconds\":" << c.collectedAtEpochSeconds << ",\"interfaces\":[";
            for (size_t i=0;i<c.interfaces.size();++i) {
                if (i) out << ',';
                const auto &n=c.interfaces[i];
                out << "{\"name\":" << jsonString(n.name) << ",\"up\":" << (n.up?"true":"false")
                    << ",\"ipv4\":" << jsonString(n.ipv4) << '}';
            }
            out << "]}";
        }
        out << ",\"differences\":[";
        for (size_t i=0;i<diff.size();++i) {
            if (i) out << ',';
            out << "{\"field\":" << jsonString(diff[i].field) << ",\"expected\":" << jsonString(diff[i].expected)
                << ",\"actual\":" << jsonString(diff[i].actual) << '}';
        }
        out << "]}";
    }
    out << "]}"; return out.str();
}
