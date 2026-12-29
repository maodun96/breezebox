#include "../components/single_fan/core.h"
#include "../components/single_fan/ui.h"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace fan_core;
static bool near(float a,float b){return std::fabs(a-b)<0.02f;}
static void sample(ControllerCore &c,uint32_t t,float r){c.sample_rpm(r,t);c.tick(t);}
static void scale_runtime(){
  assert(scale_to_output(20,0)==0 && scale_to_output(20,1)==20);
  assert(near(scale_to_output(20,50),59.59596f) && scale_to_output(20,100)==100);
  assert(output_to_scale(20,0)==0 && output_to_scale(20,20)==1);
  assert(near(output_to_scale(20,scale_to_output(20,50)),50));
  ControllerCore c;c.settings.enabled=true;c.settings.manual=50;c.settings.cal.minimum=20;
  c.tick(0);assert(near(c.output,59.59596f) && c.target==50 && c.display_percent()==50);
  c.settings.manual=30;c.tick(999);assert(c.output==50);
  c.tick(1000);assert(near(c.output,scale_to_output(20,30)));
  c.settings.manual=50;
  c.tick(2000);assert(near(c.output,59.59596f));
  c.settings.manual=100;c.tick(2100);assert(c.output==100);
  c.settings.manual=1;c.tick(2200);assert(c.output==20);
  c.settings.manual=0;c.tick(2300);assert(c.output==0);
  c.settings.manual=50;c.tick(2400);assert(near(c.output,59.59596f));
  c.enable(false);c.tick(2500);assert(c.output==0 && !c.rpm_fault);
}
static void stall(){
  ControllerCore c;c.settings.enabled=true;c.settings.manual=50;c.settings.cal.minimum=20;
  c.tick(0);c.tick(2000);
  for(unsigned i=1;i<=3;i++){uint32_t t=i*4000;c.tick(t);assert(near(c.output,59.59596f) && !c.rpm_fault);c.tick(t+1000);assert(near(c.output,59.59596f));}
  c.tick(16000);assert(c.rpm_fault && near(c.output,59.59596f));
  c.tick(75999);assert(near(c.output,59.59596f));c.tick(76000);assert(near(c.output,59.59596f));
  sample(c,76500,500);sample(c,77000,500);sample(c,77500,500);assert(!c.rpm_fault);
  ControllerCore low;low.settings.enabled=true;low.settings.manual=1;low.settings.cal.minimum=20;
  low.tick(0);low.tick(2000);
  for(uint32_t t=2500;t<=12500;t+=1000)sample(low,t,400);
  low.tick(16500);assert(low.output==50 && low.settings.cal.minimum==20);
  low.tick(17499);assert(low.output==50);low.tick(17500);assert(low.output==20);
  low.tick(18500);for(uint32_t t=19000;t<=29000;t+=1000)sample(low,t,400);
  low.tick(33000);assert(low.settings.cal.minimum==22 && low.settings.cal.auto_raised==2 && low.dirty);
}
static void rpm_open_loop(){
  ControllerCore c;c.settings.cal.valid=true;c.settings.cal.minimum=20;c.settings.cal.minimum_rpm=800;
  for(unsigned i=0;i<=50;i++)c.settings.cal.rpm_dense[i]=i*80;
  for(unsigned i=0;i<=10;i++)c.settings.cal.rpm[i]=i*400;
  assert(valid_settings(c.settings) && c.manual(2000,Unit::RPM));
  const float expected=to_pwm(c.settings.cal,c.settings.manual);
  c.tick(0);assert(c.output==50);
  for(uint32_t t=1000;t<=60000;t+=1000){sample(c,t,1700);if(t>=1000)assert(near(c.output,expected));}

  ControllerCore gap;gap.settings.cal.valid=true;gap.settings.cal.minimum=20;
  for(unsigned i=0;i<50;i++)gap.settings.cal.rpm_dense[i]=3000.0f*i/49;
  gap.settings.cal.rpm_dense[50]=3750;
  gap.settings.cal.minimum_rpm=gap.settings.cal.rpm_dense[10];
  for(unsigned i=0;i<=10;i++)gap.settings.cal.rpm[i]=gap.settings.cal.rpm_dense[i*5];
  assert(valid_settings(gap.settings) && gap.manual(3300,Unit::RPM));
  const float gap_output=to_pwm(gap.settings.cal,gap.settings.manual);
  assert(near(gap_output,98.8f));
  gap.tick(0);assert(near(gap.output,gap_output));
  for(uint32_t t=1000;t<=60000;t+=1000){sample(gap,t,3000);if(t>=1000)assert(near(gap.output,gap_output));}
}
struct Fan {float floor{20};bool twitch{},never_stop{},flat{},fail_verify{};unsigned n{};
  float read(const ControllerCore &c){++n;
    if(fail_verify && c.phase==ControllerCore::Phase::VERIFY && c.output<100)return 0;
    if(twitch && c.phase==ControllerCore::Phase::TABLE && c.output<floor)return n%3==0?0:n%3==1?30:60;
    if(!never_stop && c.output<floor)return 0;
    if(flat && c.output<=20)return 300;
    return c.output*20;
  }
};
struct SmoothFan {float read(const ControllerCore &c){return c.output*50;}};
template<class Model=Fan> static uint32_t calibrate(ControllerCore &c,Model fan={},uint32_t start=0){
  assert(c.start_calibration(start));
  for(uint32_t t=start+1000;t<start+600000;t+=1000){sample(c,t,fan.read(c));if(!c.calibrating())return t;}
  assert(false);return 0;
}
struct RecordedFan {Calibration table;float *verified_output{};
  float read(const ControllerCore &c){
    if(verified_output && c.phase==ControllerCore::Phase::VERIFY && c.output<100)*verified_output=c.output;
    return table_rpm(table,c.output);
  }
};
static void consecutive_calibrations(){
  RecordedFan case_fan,blower;
  const std::array<float,21> floor{{0,388,388,388,388,388,388,388,477,510,570,629,686,748,780,810,857,903,950,996,1043}};
  std::copy(floor.begin(),floor.end(),case_fan.table.rpm_dense.begin());
  for(unsigned i=21;i<=50;i++)case_fan.table.rpm_dense[i]=1043+(1974-1043)*(i-20)/30.0f;
  // The reported 40-90% plateau lost the raw values; use rising synthetic values with the observed 90% dip.
  blower.table.rpm={{0,210,779,1290,1710,2000,2250,2500,2800,1758,3054}};
  ControllerCore reused,fresh;
  auto t=calibrate(reused,case_fan);assert(reused.calibration_pending_save);reused.calibration_save_result(true);
  t=calibrate(reused,blower,t+1000);assert(reused.calibration_pending_save);
  auto blower_result=reused.settings.cal;reused.calibration_save_result(true);
  float verified=0;case_fan.verified_output=&verified;
  calibrate(reused,case_fan,t+1000);calibrate(fresh,case_fan,t+1000);
  assert(reused.calibration_pending_save && fresh.calibration_pending_save);
  const auto &a=reused.settings.cal,&b=fresh.settings.cal;
  assert(a.valid==b.valid && a.minimum==b.minimum && a.minimum_measured==b.minimum_measured);
  assert(a.minimum_rpm==b.minimum_rpm && a.maximum==b.maximum && a.auto_raised==b.auto_raised);
  assert(a.rpm_step==b.rpm_step && a.rpm==b.rpm && a.rpm_dense==b.rpm_dense);
  std::cout<<"case -> blower -> case equals fresh case calibration; minimum="<<a.minimum<<", blower 80%="<<blower_result.rpm[8]<<std::endl;
  assert(a.minimum_measured==2 && a.minimum==2 && verified==2 && a.minimum_rpm==388);
  assert(a.rpm_dense[50]==1974);
  for(unsigned i=0;i<floor.size();i++)assert(std::fabs(floor[i]-a.rpm_dense[i])<1);
  const std::array<float,11> expected{{0,210,779,1290,1710,2000,2250,2500,2800,2800,3054}};
  assert(blower_result.rpm==expected && valid_settings(reused.settings));
  assert(near(blower_result.rpm_dense[23],1884));
  ControllerCore overspeed;blower.table.rpm[8]=3400;calibrate(overspeed,blower);
  assert(overspeed.calibration_pending_save && overspeed.settings.cal.rpm[8]==3054 && overspeed.settings.cal.rpm[10]==3054);
}
struct TransientFan {RecordedFan fan;bool decay{},unstable{};float last_output{-1},state{};unsigned samples{};
  float read(const ControllerCore &c){
    if(c.output!=last_output){last_output=c.output;samples=0;}
    ++samples;float steady=fan.read(c);
    if(decay){state=steady+(state-steady)*std::exp(-0.5f);return state;}
    if(unstable)return steady+(samples%2?0:200);
    return samples<=2?steady*0.6f:steady;
  }
};
static void settling_calibration(){
  RecordedFan blower,case_fan;
  blower.table.rpm={{0,210,779,1290,1710,2000,2250,2500,2800,2930,3054}};
  for(unsigned i=1;i<=50;i++)case_fan.table.rpm_dense[i]=300+34*i;
  ControllerCore undershoot,decay,unstable;
  auto blower_time=calibrate(undershoot,TransientFan{blower});
  assert(blower_time<300000 && undershoot.calibration_pending_save && undershoot.settings.cal.rpm==blower.table.rpm);
  auto case_time=calibrate(decay,TransientFan{case_fan,true});
  assert(case_time<300000 && decay.calibration_pending_save && decay.settings.cal.minimum==2);
  assert(std::fabs(decay.settings.cal.minimum_rpm-334)<30);
  for(unsigned i=2;i<=15;i++)assert(decay.settings.cal.rpm_dense[i]>decay.settings.cal.rpm_dense[i-1]);
  auto unstable_time=calibrate(unstable,TransientFan{blower,false,true});
  assert(unstable_time==452000 && unstable.calibration_pending_save && valid_settings(unstable.settings));
  std::cout<<"settling: boost-fan undershoot="<<blower_time/1000<<"s, decay="<<case_time/1000
    <<"s, minimum_rpm="<<decay.settings.cal.minimum_rpm<<" (steady 334), unstable="<<unstable_time/1000<<"s\n";
  ControllerCore twitch;assert(twitch.start_calibration(0));
  uint32_t t=0;
  while(twitch.phase!=ControllerCore::Phase::TABLE || twitch.output!=18){t+=1000;sample(twitch,t,twitch.output*20);assert(t<180000);}
  sample(twitch,t+1000,30);assert(twitch.phase==ControllerCore::Phase::TABLE);
  sample(twitch,t+2000,0);assert(twitch.phase==ControllerCore::Phase::VERIFY);
  sample(twitch,t+4000,2000);assert(twitch.output==22);
  sample(twitch,t+4500,0);assert(twitch.cal_retry()==1 && twitch.output==100);
  std::cout<<"twitch stop="<<(t+2000)/1000<<"s, first retry="<<(t+4500)/1000.0f<<"s\n";
  ControllerCore gap;assert(gap.start_calibration(0));
  for(uint32_t at=1000;at<=4000;at+=1000)sample(gap,at,2000);
  for(uint32_t at=6000;at<=9000;at+=1000){sample(gap,at,2000);assert(gap.phase==ControllerCore::Phase::SIGNAL);}
  sample(gap,10000,2000);assert(gap.phase==ControllerCore::Phase::TABLE);
  ControllerCore timeout;assert(timeout.start_calibration(0));sample(timeout,600000,2000);
  assert(timeout.phase==ControllerCore::Phase::FAILED && std::string_view(timeout.cal_error)=="calibration_timeout");
}
struct WorstFan {float last_output{-1};unsigned samples{};
  float read(const ControllerCore &c){
    if(c.output!=last_output){last_output=c.output;samples=0;}
    ++samples;
    if(c.phase==ControllerCore::Phase::VERIFY && c.output<100)return samples%4==1?c.output*50:NAN;
    return c.output*50+(samples%2?0:400);
  }
};
static void dense_grid(){
  ControllerCore smooth;auto smooth_time=calibrate(smooth,SmoothFan{});
  assert(smooth.calibration_pending_save && valid_settings(smooth.settings));
  for(unsigned i=0;i<=50;i++)assert(std::fabs(smooth.settings.cal.rpm_dense[i]-i*100)<40);
  for(unsigned pwm:{94u,96u,86u,76u})assert(std::fabs(smooth.settings.cal.rpm_dense[pwm/2]-pwm*50)<40);
  ControllerCore stop;auto stop_time=calibrate(stop,Fan{33});
  assert(stop.calibration_pending_save && stop.settings.cal.minimum_measured==35 && stop.settings.cal.minimum==37);
  for(unsigned i=0;i<=15;i++)assert(stop.settings.cal.rpm_dense[i]==0);
  ControllerCore worst;auto worst_time=calibrate(worst,WorstFan{});
  assert(worst_time==486000 && worst_time<600000 && worst.cal_retry()==3 && worst.calibration_pending_save);
  std::cout<<"dense grid="<<smooth_time/1000<<"s, stop at 33%="<<stop_time/1000
    <<"s, all-unstable with three verify retries="<<worst_time/1000<<"s\n";
}
static void calibration(){
  ControllerCore c;auto t=calibrate(c);assert(t<180000 && c.calibration_pending_save);
  assert(c.settings.cal.valid && c.settings.cal.minimum_measured==20 && c.settings.cal.minimum==22);
  assert(c.settings.cal.rpm_step==2 && c.settings.cal.rpm_dense[10]>0 && c.settings.cal.rpm_dense[9]==0);
  assert(c.settings.cal.rpm[10]==c.settings.cal.rpm_dense[50] && valid_settings(c.settings));
  c.calibration_save_result(true);assert(!c.calibration_pending_save);
  c=ControllerCore{};calibrate(c,Fan{20,true});assert(c.settings.cal.valid && c.settings.cal.minimum==22);
  c=ControllerCore{};calibrate(c,Fan{2,false,true});assert(c.settings.cal.valid && c.settings.cal.minimum==2);
  c=ControllerCore{};calibrate(c,Fan{2,false,true,true});assert(c.settings.cal.minimum_measured==2 && c.settings.cal.minimum==2);
  c=ControllerCore{};t=calibrate(c,Fan{20,false,false,false,true});assert(c.settings.cal.valid && c.settings.cal.minimum==28);
  c.calibration_save_result(true);
  assert(c.start_calibration(t+1000));
  for(uint32_t at=t+2000;at<t+301000;at+=1000){
    sample(c,at,c.phase==ControllerCore::Phase::TABLE && c.output<9?0:300+17*c.output);
    if(!c.calibrating())break;
  }
  assert(c.calibration_pending_save && c.settings.cal.minimum==12);
  c=ControllerCore{};assert(c.start_calibration(0));for(uint32_t t=1000;t<=5000;t+=1000)sample(c,t,0);
  assert(c.phase==ControllerCore::Phase::FAILED && std::string_view(c.cal_error)=="no_rpm");
  c=ControllerCore{};c.sample_rpm(2000,99000);assert(c.start_calibration(100000));c.tick(104999);assert(c.calibrating());
  c.tick(105000);assert(c.phase==ControllerCore::Phase::FAILED && std::string_view(c.cal_error)=="no_rpm");
  c=ControllerCore{};assert(c.start_calibration(0));
  Fan fan;
  for(uint32_t at=1000;at<=30000;at+=1000)sample(c,at,fan.read(c));
  assert(c.phase==ControllerCore::Phase::TABLE);
  c.tick(34999);assert(c.calibrating());c.tick(35000);
  assert(c.phase==ControllerCore::Phase::FAILED && std::string_view(c.cal_error)=="no_rpm" && !c.calibration_pending_save);
  c=ControllerCore{};c.settings.cal.minimum=32;c.settings.manual=40;
  assert(c.start_calibration(0));sample(c,1000,2000);c.cancel();
  assert(c.phase==ControllerCore::Phase::IDLE && c.settings.cal.minimum==32 && c.settings.manual==40);
}
static void custom_preset(){
  ControllerCore c;
  assert(c.settings.custom==0 && c.settings.custom_unit==Unit::PWM && valid_settings(c.settings));
  assert(c.custom(35,Unit::PWM) && c.settings.custom==35 && c.settings.custom_unit==Unit::PWM);
  assert(c.settings.manual==30 && !c.settings.enabled && c.dirty && valid_settings(c.settings));
  c.dirty=false;
  assert(!c.custom(1200,Unit::RPM) && c.settings.custom==35 && !c.dirty);
  for(float invalid:{-1.0f,0.5f,101.0f,NAN})assert(!c.custom(invalid,Unit::PWM) && c.settings.custom==35);
  c.settings.cal.valid=true;c.settings.cal.minimum=20;c.settings.cal.minimum_rpm=300;
  c.settings.cal.rpm[10]=4000;c.settings.cal.rpm_dense[50]=4000;
  assert(c.custom(100,Unit::RPM) && c.settings.custom==300);
  assert(c.custom(5000,Unit::RPM) && c.settings.custom==4000 && valid_settings(c.settings));
  assert(!c.custom(100001,Unit::RPM) && c.settings.custom==4000);
  assert(c.custom(3500,Unit::RPM));
  assert(c.start_calibration(0));
  assert(!c.custom(35,Unit::PWM) && c.settings.custom==3500);
  c.cancel();
  calibrate(c);
  assert(c.settings.custom_unit==Unit::RPM && c.settings.custom==c.settings.cal.rpm[10]);
  assert(c.settings.custom==2000 && valid_settings(c.settings));
  c.settings.custom_unit=Unit::PWM;c.settings.custom=0.5f;assert(!valid_settings(c.settings));
  c.settings.custom=0;c.settings.custom_unit=Unit::RPM;c.settings.cal.valid=false;assert(!valid_settings(c.settings));
}
struct UIHost {
  int value=40; bool on=true,screen=true; int updates=0;
  void menu_timer(){} void screen_power(bool enabled){screen=enabled;}
  fan_ui::Page page(){return fan_ui::Page::MAIN;} bool automatic(){return false;} bool calibrating(){return false;}
  bool fan_on(){return on;} int speed(){return value;} void set_speed(int speed){value=speed;on=true;}
  void fan_off(){on=false;} void update(){++updates;}
};
static void ui_integration(){
  for(int tick=1;tick<=35;tick++) {
    int expected=tick>30?5:tick>15?2:tick>5?(tick%2==0?1:0):tick>1?(tick%3==0?1:0):1;
    assert(fan_ui::acceleration(tick)==expected);
  }
  fan_ui::UI ui;UIHost host;
  for(unsigned i=1;i<=31;i++)ui.poll(host,i*100,false,true,false,false,false);
  assert(host.value==82 && host.updates==23);
  ui.poll(host,33000,false,false,false,false,false);assert(ui.hold_ticks==0);
  ui.poll(host,63000,false,false,false,false,false);assert(!host.screen);
}
static void bthome_packets() {
  BleSample sample;
  auto parse = [&](std::initializer_list<uint8_t> bytes, uint16_t uuid = 0xFCD2) {
    return parse_bthome(uuid, bytes.begin(), bytes.size(), sample);
  };
  assert(parse({0x40,0x00,9,0x01,87,0x02,0x18,0xfc,0x03,0xbf,0x13,0x0c,0x28,0x0a}));
  assert(sample.temperature == -10 && near(sample.humidity,50.55f) && sample.pct == 87 && sample.mv == 2600);
  assert(parse({0x44,0x2e,100,0x2f,7,0x45,0x70,0xfe,0x4a,28,0}));
  assert(sample.temperature == -40 && sample.humidity == 100 && sample.mv == 2800 && sample.pct == 50);
  assert(parse({0x40,0x01,0,0x02,0x34,0x21,0x2e,0}));
  assert(sample.temperature == 85 && sample.humidity == 0 && sample.mv == -1 && sample.pct == 0);
  assert(parse({0x40,0x02,0,0,0x2e,50,0xfc,0x01,10}) && sample.mv == -1 && sample.pct == -1);
  assert(parse({0x40,0x01,255,0x02,0,0,0x2e,50,0x4a,0xff,0xff}) && sample.mv == 6553500 && sample.pct == 100);
  assert(parse({0x40,0x02,0,0,0x04,0xff,0xff,0xff,0x3b,1,3,5,0x3e,2,3,4,5,
                0x53,0,0x54,3,0xff,0xff,0xff,0x2e,67}));
  assert(!parse({}) && !parse({0x40}) && !parse({0x41,0x02,0,0,0x2e,9}));
  assert(!parse({0x20,0x02,0,0,0x2e,9}) && !parse({0x40,0x02,0,0,0x2e,9},0xfe95));
  assert(!parse({0x40,0x3a,1}) && !parse({0x40,0x0c,1,2}) && !parse({0x40,0x02,0,0}));
  assert(!parse({0x40,0x2e,8}) && !parse({0x40,0x02,0,0,0xff,0x2e,9}));
  assert(!parse({0x40,0x02,0,0,0x2e,101}) && !parse({0x40,0x02,0x35,0x21,0x2e,50}));
  assert(!parse({0x40,0x02,0,0,0x2e,50,0x0c,1}) && !parse({0x40,0x02,0,0,0x2e,50,0x54}));
  assert(!parse({0x40,0x02,0,0,0x2e,50,0x53,2,0}));
  // Real pvvx v5.9 alternating frames. The voltage-only one cannot refresh the sample.
  assert(parse({0x40,0x00,0x0e,0x01,0x5d,0x02,0xf9,0x08,0x03,0x97,0x1c}));
  assert(near(sample.temperature,22.97f) && near(sample.humidity,73.19f) && sample.pct == 93 && sample.mv == -1);
  assert(!parse({0x40,0x00,0x0e,0x0c,0x83,0x0b,0x10,0,0x11,1}));
  assert(sample.pct == 93 && sample.mv == -1);
  for (auto [mv,pct] : {std::pair{2000,0}, {2500,0}, {2600,10}, {2700,20}, {2750,35},
                         {2800,50}, {2850,65}, {2900,80}, {2950,90}, {3000,100}, {3300,100}})
    assert(cr2032_percent(mv) == pct);
}

static void external_sensor() {
  ControllerCore c;
  assert(valid_settings(c.settings) && !c.external() && !c.settings.ext_sensor.bound);
  c.settings.sensor_source = SensorSource::EXTERNAL;
  assert(!valid_settings(c.settings));
  auto &cfg = c.settings.ext_sensor;
  cfg.bound = true;
  std::copy_n("A4:C1:38:46:6B:6F",18,cfg.mac.begin());
  std::copy_n("bthome",7,cfg.driver.begin());
  assert(valid_settings(c.settings));
  cfg.mac[0]='a'; assert(!valid_settings(c.settings)); cfg.mac[0]='A';
  Settings old = c.settings;
  old.cal.valid = true; old.cal.rpm[10] = old.cal.rpm_dense[50] = 2400;
  old.points[0] = {25,8}; old.manual = 57; old.enabled = true; old.ext_handle = 37;
  std::copy_n("lywsd03mmc",11,old.ext_sensor.driver.begin());
  assert(!valid_settings(old) && migrate_ext_binding(old) && valid_settings(old));
  assert(old.sensor_source == SensorSource::INTERNAL && !old.ext_sensor.bound && !old.ext_handle);
  assert(old.cal.valid && old.cal.rpm[10] == 2400 && old.cal.rpm_dense[50] == 2400);
  assert(old.points[0].temp == 25 && old.points[0].value == 8 && old.enabled && old.manual == 57);
  assert(!migrate_ext_binding(old) && !migrate_ext_binding(c.settings));
  c.settings.enabled=c.settings.automatic=true;
  c.boot(0);c.sample_temperature(35,120000);c.sample_humidity(91);c.tick(180000);
  assert(!c.temp_fault && std::isnan(c.temperature) && std::isnan(c.humidity) && c.output==0);
  c.tick(180001);assert(c.temp_fault && c.output==100);
  c.enable(false);c.tick(180002);assert(c.temp_fault && c.output==0);
  // Power-off stays off even when temp_fault triggers in automatic mode from off state.
  ControllerCore off_auto;off_auto.settings.ext_sensor=cfg;off_auto.settings.sensor_source=SensorSource::EXTERNAL;
  off_auto.settings.enabled=false;off_auto.settings.automatic=true;off_auto.boot(0);
  off_auto.tick(180001);assert(off_auto.temp_fault && off_auto.output==0);
  // Manual mode keeps manual speed during external temp_fault.
  off_auto.manual(40,Unit::PWM);off_auto.tick(181001);off_auto.tick(182001);
  assert(off_auto.temp_fault && near(off_auto.output,scale_to_output(off_auto.settings.cal.minimum,40)));
  c.sample_external({25,67,3049},180003); assert(!c.temp_fault && c.humidity==67 && c.temperature==25);
  c.settings.sensor_source=SensorSource::INTERNAL;c.reset_temperature(190000);
  c.sample_external({14,11,3100},190001);assert(std::isnan(c.temperature));
  c.tick(200000);assert(c.temp_fault);c.sample_temperature(30,200001);assert(c.temp_fault);
  c.sample_temperature(31,200002);assert(!c.temp_fault);

  // Each new reading restarts the 180 s safety deadline.
  ControllerCore listening;
  listening.settings.sensor_source = SensorSource::EXTERNAL;
  listening.settings.ext_sensor = cfg;
  listening.boot(0);
  listening.sample_external({25, 67}, 1000);
  listening.sample_external({26, 68}, 54000);
  listening.tick(234000);
  assert(!listening.temp_fault && listening.temperature == 26);
  listening.tick(234001);
  assert(listening.temp_fault);
}
static void sensor_offset() {
  Settings s;
  assert(valid_settings(s) && s.temp_offset == 0 && s.humidity_offset == 0);
  s.temp_offset = -10; s.humidity_offset = 30; assert(valid_settings(s));
  s.temp_offset = 10.01f; assert(!valid_settings(s));
  s.temp_offset = 0.15f; assert(!valid_settings(s));
  s.temp_offset = NAN; assert(!valid_settings(s));
  s.temp_offset = 0; s.humidity_offset = 30.01f; assert(!valid_settings(s));
  s.humidity_offset = 0.5f; assert(!valid_settings(s));
  assert(!std::signbit(normalized_offset(-0.0f, 10)));
  assert(near(normalized_offset(1.20001f, 10), 1.2f));
  ControllerCore c; c.boot(0); c.settings.temp_offset = -2; c.settings.humidity_offset = 5;
  assert(!c.raw_fresh(0)); c.sample_temperature(28.5f, 100); c.sample_humidity(98);
  assert(near(c.temperature, 26.5f) && c.humidity == 100 && c.raw_humidity == 98);
  c.settings.humidity_offset = -30; c.sample_humidity(4); assert(c.humidity == 0);
  c.settings.temp_offset = 1; c.apply_offsets(10100); assert(c.raw_fresh(10100) && near(c.temperature, 29.5f));
  c.apply_offsets(10101); assert(!c.raw_fresh(10101) && std::isnan(c.temperature) && std::isnan(c.humidity));
  c.sample_temperature(32, 11000); c.sample_humidity(60); c.settings.enabled = true; c.settings.automatic = true;
  c.tick(11000); assert(near(c.target, curve(c.settings, 33)));
  c.settings.sensor_source = SensorSource::EXTERNAL; c.reset_temperature(12000); c.sample_external({20, 40}, 12001);
  c.sample_temperature(40, 12002); c.sample_humidity(70); c.apply_offsets(12002);
  assert(c.temperature == 20 && c.humidity == 40 && c.raw_temperature == 40 && c.raw_humidity == 70);
  c.sample_temperature(NAN, 12003); c.sample_humidity(NAN);
  assert(c.temperature == 20 && c.humidity == 40 && std::isnan(c.raw_temperature) && std::isnan(c.raw_humidity));
  c.settings.sensor_source = SensorSource::INTERNAL; c.reset_temperature(13000);
  c.sample_temperature(30, 13001); c.sample_humidity(55); assert(c.temperature == 31 && c.humidity == 25);
  c.tick(23001); assert(c.temp_fault && std::isnan(c.temperature));
  c.sample_temperature(30, 23002); assert(c.temp_fault); c.sample_temperature(30, 23003); assert(!c.temp_fault);
  c.settings.temp_offset = -3; c.settings.humidity_offset = 4;
  assert(c.start_calibration(24000)); c.cancel();
  assert(c.settings.temp_offset == -3 && c.settings.humidity_offset == 4);
  ControllerCore wrap; wrap.sample_temperature(1, UINT32_MAX - 100); assert(wrap.raw_fresh(50));
}
void screen_rotation(){
  Settings s; assert(s.screen_rotation==0 && valid_settings(s));
  s.screen_rotation=180; assert(valid_settings(s));
  for(uint16_t v:{uint16_t(90),uint16_t(270),uint16_t(1)}){s.screen_rotation=v; assert(!valid_settings(s));}
}
int main(){screen_rotation();sensor_offset();bthome_packets();external_sensor();ui_integration();scale_runtime();stall();rpm_open_loop();consecutive_calibrations();settling_calibration();dense_grid();calibration();custom_preset();std::cout<<"core tests passed\n";}
