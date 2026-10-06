#include "mechanism/WorldControl.h"
#include "WorldProfileData.h"
#include <iostream>
#include <stdexcept>
namespace w=rock_interactive_objects::world;
namespace c=rock_interactive_objects::cryo;
namespace m=rock_interactive_objects::mechanism;
void check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
int main(){try{
    std::array<w::Frame,3> panel{{{{0,0,0},{},1},{{0,5,0},{},1},{{0,10,0},{},1}}};
    w::Profile sliding;sliding.pushFrames=panel;
    check(std::abs(w::push(sliding,.3,{50,3,90},{0,2,0})-.5)<1e-7,"panel contact did not push a partial door");
    check(std::abs(w::push(sliding,.7,{-50,7,5},{0,-2,0})-.5)<1e-7,"opposite-side contact did not close a partial door");
    check(std::abs(w::push(sliding,.5,{10,5,30},{3,0,0})-.5)<1e-7,"tangential contact invented door travel");
    sliding.pushFrames={};check(w::push(sliding,.4,{},{0,10,0})==.4,"missing collision path advanced a door");
    w::Press press;
    check(!press.update(true,2,1,.01),"spawn inside activated button");
    check(!press.update(false,2,1,.01),"side/back entry activated button");
    check(!press.update(true,2.1,1,.01),"back entry armed button");
    check(!press.update(true,-2,1,.01),"withdrawal activated");
    check(!press.update(true,.3,1,.01),"shallow press activated");
    check(press.update(true,.9,1,.01),"physical press did not activate");
    check(!press.update(true,1.1,1,.01),"holding button repeated activation");
    check(!press.update(true,.2,1,.01),"partial withdrawal rearmed");
    check(!press.update(true,1,1,.01),"partial withdrawal allowed repeat");
    press.update(false,-2,1,.01);check(press.update(true,1,1,.01),"withdrawn button did not rearm");
    for(int i=0;i<30;++i)check(!press.update(false,-10,1,.01),"withdrawn hand fired button");
    check(press.progress==0,"unheld button did not spring back");
    const w::Frame root{{100,-200,40},m::fromUnitAxisAngle({0,0,1},1.2),1.7};
    for(const auto& p:w::authored::profiles){
        check(!p.tracks.empty()&&p.fingers.size()==15&&p.contactFrames.size()==81&&p.pushFrames.size()==(p.kind==w::Kind::Grab?81:0),"bad compiled profile");
        for(const auto& track:p.tracks){check(track.samples.size()==81,"partial track");for(const auto& f:track.samples)check(c::valid(f),"invalid source frame");}
        for(bool left:{false,true})for(double progress:{0.,.3,.7,1.}){
            c::Grip grip;std::copy(p.fingers.begin(),p.fingers.end(),grip.fingers.begin());if(left)grip=c::mirrorGrip(grip);
            const auto hand=w::hand(p,progress,left,1,root);
            check(m::length(c::point(hand,c::palmPoint(grip))-c::point(root,w::contact(p,progress)))<1e-5,"scaled instance contact drift");
            check(hand.scale==1,"object scale resized hand");
        }
        if(p.kind==w::Kind::Press){
            check(p.pressTravel>.1&&p.pressTravel<8,"invalid source button travel");
            const auto origin=w::contact(p,0);std::array<w::Vec3,1> pt{origin+w::Vec3{p.pressRadius+3,0,0}+p.pressAxis*3};
            auto probe=w::probe(p,pt);w::Press control;
            check(!probe.inside&&probe.depth>0,"outside back probe lost side of plane");
            control.update(probe.inside,probe.depth,p.pressTravel,.01);
            pt[0]=origin+p.pressAxis*3;probe=w::probe(p,pt);
            check(!control.update(probe.inside,probe.depth,p.pressTravel,.01),"lateral back entry pressed button");
            continue;
        }
        // Follow the authored contact forward and backward, including compound
        // wheel/door motion. This catches a contact accidentally on a hinge axis.
        double progress=0;auto previous=w::contact(p,0);
        for(int i=1;i<=80;++i){auto next=w::contact(p,double(i)/80);progress=w::advance(p,progress,next-previous);previous=next;}
        check(progress>.98,"source path cannot be driven forward");
        for(int i=79;i>=0;--i){auto next=w::contact(p,double(i)/80);progress=w::advance(p,progress,next-previous);previous=next;}
        check(progress<.02,"source path cannot be driven backward");
        check(w::advance(p,progress,{})==progress,"stationary hand moved mechanism");
    }
    std::cout<<"PASS physical press/rearm, all authored forward/reverse paths, mirrored contacts and scaled instances\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
