"""Execute production boot selection with simulated NVS absence/read errors."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

root = Path(__file__).parents[1]
source = (root/'components/single_fan/single_fan.cpp').read_text()
read_config = source.split('bool Controller::read_config(')[1].split('bool Controller::parse_printer(')[0]
required = re.search(r'const char \*required\[\]\s*=\s*\{(.*?)\};', read_config, re.S)[1]
legacy_record = {'enabled', 'automatic', 'english', 'prompt_seen', 'manual_unit',
                 'curve_unit', 'power', 'manual', 'last_pwm', 'last_rpm',
                 'pulses', 'points', 'cal'}
assert {key.strip().strip('"') for key in required.split(',')} <= legacy_record
assert 'get_header("X-Fan-Request")' in source and '*header != "1"' in source
assert 'core.raw_fresh(millis()) && std::isfinite(core.raw_temperature)' in source
assert 'core.raw_fresh(millis()) && std::isfinite(core.raw_humidity)' in source
compact = re.sub(r'\s+', '', read_config)
assert 'if(!o["custom_unit"].isNull())' in compact and '{"custom",&s.custom}' in compact
probe = source.split('static constexpr uint32_t CONFIG_KEY')[1].split('static const char *calibration_label')[0]
setup = '  power_output_' + source.split('void Controller::setup() {')[1].split('  power_output_',1)[1].split('  temperature_source_')[0]
code = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <string>
#include <iostream>
constexpr int ESP_OK=0, ESP_ERR_NVS_NOT_FOUND=1, NVS_READONLY=0;
using nvs_handle_t=int;
int open_error=0, blob_error[2]={1,1}, closes=0, probes=0;
bool readable[2]={false,false}, valid[2]={false,false}, save_ok=true;
int nvs_open(const char*,int,nvs_handle_t* h){*h=1;return open_error;}
int nvs_get_blob(nvs_handle_t,const char* key,void*,size_t*) {++probes;return blob_error[std::stoul(key)-0x53464E20];}
void nvs_close(nvs_handle_t){++closes;}
unsigned millis(){return 0;}
using JsonObject=int;
namespace json {template<class F> bool parse_json(const std::string& s,F f){return f(s[0]-'0');}}
struct Settings {int id=-1;};
struct Record {uint32_t seq{};char json[2048]{};};
struct Preference {
 unsigned i;
 bool load(Record* r){if(!readable[i])return false;r->seq=i+1;r->json[0]='0'+i;return true;}
};
struct Preferences {template<class T> Preference make_preference(unsigned key,bool){return {key-0x53464E20};}} preferences;
auto* global_preferences=&preferences;
struct Core {Settings settings;bool config_fault=false,save_fault=false,dirty=false;void boot(unsigned){}};
struct Output {void turn_off(){} void set_level(float){}} output;
struct Controller {
 Core core;Preference slots_[2];uint32_t sequence_=0;int saves=0;
 Output *power_output_=&output,*pwm_output_=&output;
 bool read_config(JsonObject obj,Settings& s,bool* migrated){s.id=obj;*migrated=obj==0;return valid[obj];}
 bool save(){++saves;core.save_fault=!save_ok;if(save_ok)core.config_fault=false;return save_ok;}
 void load_printer(){} void apply_rotation(){}
 void setup();
};
'''
code += '\nstatic constexpr uint32_t CONFIG_KEY' + probe
code += '\nvoid Controller::setup() {' + setup + '\n}\n'
code += r'''
void reset(){open_error=0;closes=probes=0;save_ok=true;for(int i=0;i<2;i++){blob_error[i]=1;readable[i]=valid[i]=false;}}
int main(){
 assert(CONFIG_KEY==0x53464E20);
 reset();Controller first;first.setup();assert(!first.core.config_fault && first.saves==1 && first.core.settings.id==-1 && closes==1 && probes==2);
 reset();Controller factory_reset;factory_reset.setup();assert(!factory_reset.core.config_fault && factory_reset.saves==1);
 reset();readable[0]=valid[0]=true;blob_error[0]=0;Controller reboot;reboot.setup();assert(!reboot.core.config_fault && reboot.saves==0 && reboot.core.settings.id==0 && probes==0);
 reset();readable[0]=true;blob_error[0]=0;Controller corrupt;corrupt.setup();assert(corrupt.core.config_fault && corrupt.saves==0);
 reset();blob_error[1]=0;Controller wrong_length;wrong_length.setup();assert(wrong_length.core.config_fault && wrong_length.saves==0);
 reset();blob_error[0]=2;Controller io_error;io_error.setup();assert(io_error.core.config_fault && io_error.saves==0 && closes==1);
 reset();open_error=2;Controller open_failed;open_failed.setup();assert(open_failed.core.config_fault && open_failed.saves==0 && closes==0);
 reset();open_error=1;Controller no_namespace;no_namespace.setup();assert(!no_namespace.core.config_fault && no_namespace.saves==1);
 reset();save_ok=false;Controller write_failed;write_failed.setup();assert(!write_failed.core.config_fault && write_failed.core.save_fault && write_failed.saves==1);
 reset();readable[0]=readable[1]=true;valid[0]=true;blob_error[0]=blob_error[1]=0;Controller backup;backup.setup();assert(!backup.core.config_fault && backup.saves==0 && backup.core.settings.id==0 && backup.core.dirty);
 reset();readable[0]=readable[1]=valid[0]=valid[1]=true;Controller newest;newest.setup();assert(newest.core.settings.id==1 && newest.saves==0 && !newest.core.dirty);
 std::cout << "PASS config boot: fresh/reset initialization, valid backup, newest record, damaged/incorrect length/read errors preserved, initialization save failure\n";
}
'''
with tempfile.TemporaryDirectory(prefix='fan-config-boot-') as tmp:
    cpp = Path(tmp)/'test.cpp'; binary = Path(tmp)/'test'
    cpp.write_text(code)
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(cpp),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)

# Exercise the production configuration and offset command with ArduinoJson.
arduino = list((root/'.esphome').rglob('*/src/ArduinoJson.h'))
if arduino:
    header = arduino[0].parent
    config_json = source.split('void Controller::config_json(')[1].split('bool Controller::read_config(')[0]
    read_impl = source.split('bool Controller::read_config(')[1].split('bool Controller::parse_printer(')[0]
    offset_impl = source.split('  if (op == "sensor_offset") {')[1].split('  if (op == "auto") {')[0]
    finish_impl = source.split('void Controller::finish_command()')[1].split('bool Controller::canHandle', 1)[0]
    assert 'this->defer([this, job, payload, post]' in source and 'finish_command();' in source
    offset_code = r"""
#include <ArduinoJson.h>
#include <cassert>
#include <cstring>
#include <string>
#include "core.h"
using namespace fan_core;
struct BleSensorHub {static bool parse_config(JsonObject, ExtSensorConfig&) {return false;}};
uint32_t millis(){return 500;}
struct Controller {
 ControllerCore core; bool save_ok=true, offset_screen_refresh_=false; void apply_rotation(){}
 int output_updates=0, publishes=0; float ha_temp=NAN, ha_humidity=NAN;
 struct Screen {Controller* owner; int updates=0; float temp=0, target=0; void update(){++updates;temp=owner->core.temperature;target=owner->core.target;}} screen{this}, *screen_=&screen;
 void apply_output(){++output_updates;} void publish(){++publishes;ha_temp=core.temperature;ha_humidity=core.humidity;}
 void finish_command();
 bool save() {if (save_ok) core.dirty=false; return save_ok;}
 void config_json(JsonObject, const Settings&);
 bool read_config(JsonObject, Settings&, bool* migrated=nullptr);
 bool offset(JsonObject o) {if (core.calibrating()) return false; if (true) {
""" + offset_impl + r"""
 return false; }
};
void Controller::finish_command()""" + finish_impl + "\nvoid Controller::config_json(" + config_json + "\nbool Controller::read_config(" + read_impl + r"""
int main() {
 Controller c; JsonDocument doc; auto o=doc.to<JsonObject>();
 c.config_json(o,c.core.settings); bool migrated=false; Settings legacy;
 o.remove("temp_offset"); o.remove("humidity_offset");
 assert(c.read_config(o,legacy,&migrated) && legacy.temp_offset==0 && legacy.humidity_offset==0);
 o["temp_offset"] = nullptr; assert(!c.read_config(o,legacy,&migrated));
 o["temp_offset"] = "1"; assert(!c.read_config(o,legacy,&migrated));
 o["temp_offset"] = true; assert(!c.read_config(o,legacy,&migrated));
 o["temp_offset"] = 1.25; assert(!c.read_config(o,legacy,&migrated));
 o["temp_offset"] = 1.2; o["humidity_offset"] = 31; assert(!c.read_config(o,legacy,&migrated));
 o["humidity_offset"] = -5; assert(c.read_config(o,legacy,&migrated));
 assert(legacy.temp_offset==1.2f && legacy.humidity_offset==-5);
 JsonDocument cmd; auto v=cmd.to<JsonObject>(); v["temp_offset"] = -2.0; v["humidity_offset"] = 5;
 c.core.sample_temperature(28,100); c.core.sample_humidity(50); c.core.dirty=true;
 c.core.settings.enabled=true; c.core.settings.automatic=true;
 c.save_ok=false; assert(!c.offset(v)); c.finish_command();
 assert(c.core.dirty && c.core.settings.temp_offset==0 && c.core.temperature==28 && c.screen.updates==0);
 c.save_ok=true; assert(c.offset(v)); c.finish_command();
 assert(!c.core.dirty && c.core.temperature==26 && c.core.humidity==55);
 assert(c.screen.updates==1 && c.screen.temp==26 && c.screen.target==curve(c.core.settings,26));
 assert(c.publishes==2 && c.output_updates==2 && c.ha_temp==26 && c.ha_humidity==55);
 c.finish_command(); assert(c.screen.updates==1);
 c.core.settings.sensor_source=SensorSource::EXTERNAL; c.core.sample_external({19,40},500);
 assert(c.offset(v)); c.finish_command(); assert(c.screen.updates==1 && c.core.temperature==19 && c.core.humidity==40);
 c.core.settings.sensor_source=SensorSource::INTERNAL;
 c.core.start_calibration(500); assert(!c.offset(v)); c.core.cancel();
 v["humidity_offset"] = true; assert(!c.offset(v));
 v.remove("humidity_offset"); assert(!c.offset(v));
 JsonDocument encoded; auto output=encoded.to<JsonObject>(); c.config_json(output,c.core.settings);
 assert(output["temp_offset"].as<float>()==-2 && output["humidity_offset"].as<float>()==5);
}
"""
    with tempfile.TemporaryDirectory(prefix='fan-offset-') as tmp:
        cpp = Path(tmp)/'offset.cpp'; binary = Path(tmp)/'offset'
        cpp.write_text(offset_code)
        subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-Wno-deprecated-declarations',
                        '-fsanitize=address,undefined','-I',str(header),'-I',str(root/'components/single_fan'),
                        str(cpp),'-o',str(binary)],check=True)
        subprocess.run([str(binary)],check=True)
    print('PASS offset config and command: legacy records, JSON types, validation, save rollback and success')
else:
    print('SKIP offset JSON integration: ArduinoJson headers unavailable')

# Screen rotation: legacy NVS records lack the field and must default to 0; stored values are strictly 0 or 180.
assert 'integer("screen_rotation", 180, v) || (v != 0 && v != 180)' in read_config
assert '} else if (migrated) s.screen_rotation = 0;' in read_config
assert '"screen_rotation"' not in required
assert 'core.boot(millis());\n  apply_rotation();' in source
