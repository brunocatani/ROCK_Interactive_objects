#include "mechanism/CryopodControl.h"
#include "CryopodGripData.h"
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace c=rock_interactive_objects::cryo;
namespace m=rock_interactive_objects::mechanism;
void check(bool value,const char* reason){if(!value)throw std::runtime_error(reason);}
void close(double a,double b,const char* reason){check(std::abs(a-b)<1e-6,reason);}
void close(m::Vec3 a,m::Vec3 b,const char* reason){check(m::length(a-b)<1e-6,reason);}

int main(){
    try{
        const auto& right=c::authored::kRight;
        const auto left=c::mirrorGrip(right);
        check(c::valid(right.handInLever)&&c::valid(left.handInLever),"invalid wrist frame");
        for(int i=0;i<15;++i){
            check(c::valid(right.fingers[i])&&c::valid(left.fingers[i]),"invalid finger frame");
            const auto p=right.fingers[i].position;
            close(left.fingers[i].position,{p.x,p.y,-p.z},"left finger translation basis");
        }
        const auto mirroredTwice=c::mirrorGrip(left);
        close(mirroredTwice.handInLever.position,right.handInLever.position,"mirror is not reversible");
        close(m::angularDistance(mirroredTwice.handInLever.rotation,right.handInLever.rotation),0,"mirror rotation differs");

        // Engine storage uses columns of the active matrix as its stored rows.
        const auto q=m::fromUnitAxisAngle({0,0,1},1.5707963267948966);
        const auto stored=c::toNiRotation(q);
        close({stored[0],stored[1],stored[2]},{0,1,0},"Ni vector transpose convention");
        auto recovered=c::fromNiRotation(stored);
        check(recovered.has_value(),"valid rotation rejected");
        close(m::rotateVector(*recovered,{1,0,0}),{0,1,0},"Ni rotation conversion");
        auto reflected=stored;for(int i=0;i<3;++i)reflected[i]=-reflected[i];
        check(!c::fromNiRotation(reflected),"reflected Ni rotation accepted");

        for(const auto& parent:std::array<c::Frame,3>{{{},{{50,-40,10},q,1.7},{{-30,22,200},m::fromUnitAxisAngle({1,0,0},.8),.65}}}){
            for(const auto& grip:std::array<c::Grip,2>{right,left}){
                for(double fraction:{0.,.25,.5,.75,1.}){
                    const double angle=c::kOpenAngle*fraction;
                    const auto part=c::compose(parent,c::leverFrame(angle));
                    const auto hand=c::placedHand(parent,angle,grip,1);
                    close(c::point(hand,c::localPoint(grip.handInLever,grip.contact)),c::point(part,grip.contact),"contact slipped under rotation/scale");
                    close(hand.scale,1,"object scale changed hand size");
                    close(c::localPoint(parent,c::point(parent,grip.contact)),grip.contact,"parent-space roundtrip");
                }
            }
        }
        c::HingeDrive drive;
        const auto input=[&](double angle){return c::point(c::leverFrame(angle),right.contact);};
        check(drive.begin(0,input(0)),"grab refused");
        for(double fraction:{.25,.5,.75,1.,.75,.3}){
            check(drive.move(input(c::kOpenAngle*fraction)),"valid motion refused");
            close(drive.angle(),c::kOpenAngle*fraction,"hinge does not follow raw motion");
        }
        const auto held=drive.angle();check(!drive.move(c::kPivot),"singular input accepted");close(drive.angle(),held,"singular input moved hinge");
        drive.release();check(!drive.move(input(0)),"released hinge moved");close(drive.angle(),held,"release did not hold");
        check(drive.begin(held,input(held)),"regrab refused");check(drive.move(input(0)),"closing refused");close(drive.angle(),0,"regrab jumped coordinate");
        check(drive.move(input(.2)),"limit input refused");close(drive.angle(),0,"closed stop exceeded");

        c::EndpointGate gate;
        check(!gate.request(c::kOpenAngle,c::DoorState::Closed,false,false),"stationary grab activated pod");
        check(!gate.request(c::kOpenAngle*.5,c::DoorState::Closed,false,true),"partial pull activated pod");
        check(!gate.request(c::kOpenAngle,c::DoorState::Closed,true,true),"blocked lever activated pod");
        c::EndpointGate releaseGate;
        check(!releaseGate.request(c::kOpenAngle*.49,c::DoorState::Closed,false,true,true),"release below halfway opened pod");
        check(!releaseGate.request(c::kOpenAngle*.5,c::DoorState::Closed,false,false,true),"stationary release opened pod");
        check(!releaseGate.request(c::kOpenAngle*.5,c::DoorState::Closed,true,true,true),"blocked midpoint release activated");
        auto halfOpen=releaseGate.request(c::kOpenAngle*.5,c::DoorState::Closed,false,true,true);
        check(halfOpen&&*halfOpen,"halfway release did not open");
        check(!releaseGate.request(c::kOpenAngle,c::DoorState::Closed,false,true,true),"released duplicate opening");
        check(releaseGate.settled(c::DoorState::Open,false),"halfway request did not settle");
        check(!releaseGate.request(c::kOpenAngle*.51,c::DoorState::Open,false,true,true),"release before closing midpoint closed pod");
        auto halfClose=releaseGate.request(c::kOpenAngle*.5,c::DoorState::Open,false,true,true);
        check(halfClose&&!(*halfClose),"halfway release did not close");
        auto open=gate.request(c::kOpenAngle,c::DoorState::Closed,false,true);check(open&&*open,"opening endpoint not dispatched");
        check(!gate.request(c::kOpenAngle,c::DoorState::Closed,false,true),"duplicate activation");
        check(!gate.settled(c::DoorState::Opening,false),"moving native lever settled");
        check(!gate.settled(c::DoorState::Open,true),"pod's blocked transition ignored");
        check(gate.settled(c::DoorState::Open,false),"native open not acknowledged");
        auto shut=gate.request(0,c::DoorState::Open,false,true);check(shut&&!(*shut),"closing endpoint not dispatched");
        gate.cancel();check(!gate.pending(),"cancel retained activation");
        check(!gate.request(0,c::DoorState::Closed,false,true),"already closed toggled open");
        std::cout<<"PASS cryopod contact frames, mirrored fingers, Ni storage, hinge drive/regrab/stops and exactly-once native endpoint policy\n";
        return EXIT_SUCCESS;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return EXIT_FAILURE;}
}
