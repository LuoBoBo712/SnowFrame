#pragma once
namespace gallery {
enum class Card : unsigned {Checking, Ready, Missing, Error};
struct Status {bool demo; bool far; Card card; bool meili=false; Card meiliCard=Card::Checking;};
void init(bool enabled);
Status status();
void setDemo(bool enabled);
void select(bool far);
void selectMeili();
// Only the rendering task may change the active model between frames.
bool service(long long nowUs);
int lightTime(int day,int actualSecond,long long nowUs);
}
