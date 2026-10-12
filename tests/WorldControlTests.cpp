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
    bool allPaths=true;
    for(const auto& original:w::authored::profiles){
      check(!w::pushAllowed(original,0),"resting closed panel accepted a push");
      if(original.kind==w::Kind::CoveredButton){
        check(!w::buttonAccessible(original,0)&&!w::buttonAccessible(original,original.coverClearance-.001),"covered button admitted an obstructed press");
        check(w::buttonAccessible(original,original.coverClearance)&&w::buttonAccessible(original,1),"exposed button inaccessible");
        const auto button=w::buttonProfile(original);w::Press press;
        const auto origin=w::contact(button,0);std::array<w::Vec3,1> finger{origin+button.pressAxis*button.pressTravel};
        auto probe=w::probe(button,finger);
        check(!press.update(probe.inside,probe.depth,button.pressTravel,.01),"opening cover onto hand fired button");
        finger[0]=origin-button.pressAxis*3;probe=w::probe(button,finger);press.update(probe.inside,probe.depth,button.pressTravel,.01);
        finger[0]=origin+button.pressAxis*button.pressTravel;probe=w::probe(button,finger);
        check(press.update(probe.inside,probe.depth,button.pressTravel,.01),"exposed native button stroke did not fire");
        check(!press.update(probe.inside,probe.depth,button.pressTravel,.01),"holding vault button repeated activation");
        check(w::contact(button,1).z<w::contact(button,0).z,"vault button native press direction inverted");
      }
      if(original.kind==w::Kind::Grab){check(!w::pushAllowed(original,original.startingEnd),"latched source phase accepted a push");check(w::pushAllowed(original,1),"open panel cannot be pushed closed");}
      for(std::size_t site=0;site<std::max(std::size_t(1),original.grabSites.size());++site){
        const auto p=w::atSite(original,site);
        check(!p.tracks.empty()&&p.fingers.size()==15&&p.contactFrames.size()==81&&p.pushFrames.size()==(p.kind==w::Kind::Grab?81:0),"bad compiled profile");
        for(const auto& track:p.tracks){check(track.samples.size()==81,"partial track");for(const auto& f:track.samples)check(c::valid(f),"invalid source frame");}
        for(bool left:{false,true})for(double progress:{0.,.3,.7,1.}){
            c::Grip grip;std::copy(p.fingers.begin(),p.fingers.end(),grip.fingers.begin());if(left)grip=c::mirrorGrip(grip);
            const auto hand=w::hand(p,progress,left,1,root);
            check(m::length(c::point(hand,c::palmPoint(grip))-c::point(root,w::contact(p,progress)))<1e-5,"scaled instance contact drift");
            check(hand.scale==1,"object scale resized hand");
            if(!original.grabSites.empty()){
                const auto part=c::compose(root,w::sample(p.contactFrames,progress));
                const auto outward=m::rotateVector(part.rotation,original.grabSites[site].outward);
                check(m::dot(hand.position-c::point(root,w::contact(p,progress)),outward)>1,"door grip put wrist inside panel or reversed the approach");
                const auto forward=m::rotateVector(hand.rotation,{1,0,0});
                check(m::dot(forward,outward)<-.8,"door grip twisted wrist along or away from surface");
            }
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
        double progress=0;int direction=0;
        check(w::drive(p,0,{},.05,direction)==0,"stationary acquisition started source motion");
        auto stroke=[&](int sign){
            const auto origin=w::contact(p,progress);
            for(int i=int((sign<0&&progress>=p.settlingStart?p.settlingStart:progress)*80)+sign;i>=0&&i<=80;i+=sign){const auto delta=w::contact(p,double(i)/80)-origin;if(m::length(delta)>1)return delta;}
            return w::Vec3{};
        };
        auto previous=w::contact(p,0);
        for(int i=1;i<=80;++i){auto next=w::contact(p,double(i)/80);auto delta=next-previous;if(!direction&&m::length(delta)<.001)delta=stroke(1);const int steps=std::max(1,int(std::ceil(p.sourceDuration/80/.05)));for(int n=0;n<steps;++n)progress=w::drive(p,progress,previous+(next-previous)*(double(n+1)/steps)-w::contact(p,progress)+(direction?w::Vec3{}:delta),p.sourceDuration/80/steps,direction);previous=next;}
        for(int i=0;i<6000&&progress<.999999;++i){auto before=progress;progress=w::drive(p,progress,{},.05,direction);if(progress==before)break;}
        if(progress<=.98){std::cerr<<p.id<<" forward stopped at "<<progress<<" direction="<<direction<<'\n';allPaths=false;}
        direction=0;
        (void)w::drive(p,progress,stroke(-1),0,direction);
        previous=w::contact(p,1);
        for(int i=79;i>=0;--i){auto next=w::contact(p,double(i)/80);auto delta=next-previous;if(!direction&&m::length(delta)<.001)delta=stroke(-1);const int steps=std::max(1,int(std::ceil(p.sourceDuration/80/.05)));for(int n=0;n<steps;++n)progress=w::drive(p,progress,previous+(next-previous)*(double(n+1)/steps)-w::contact(p,progress)+(direction?w::Vec3{}:delta),p.sourceDuration/80/steps,direction);previous=next;}
        for(int i=0;i<6000&&progress>1e-6;++i){auto before=progress;progress=w::drive(p,progress,{},.05,direction);if(progress==before)break;}
        if(progress>=.02){std::cerr<<p.id<<" backward stopped at "<<progress<<" direction="<<direction<<'\n';allPaths=false;}
        check(w::advance(p,progress,{})==progress,"stationary hand moved mechanism");
    }
    }
    check(allPaths,"source paths cannot be fully driven");
    std::cout<<"PASS physical press/rearm, all authored forward/reverse paths, mirrored contacts and scaled instances\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
