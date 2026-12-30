#pragma once
namespace gallery {
// Stable USB selector numbers, also used by the single-slot TF loader.
enum Scene : int { Close=0, Wide=1, Meili=2, Namcha=3, Everest=4 };
// Ready means a TF entry exists with the expected size. Its payload is
// checked in full on selection, before the first frame can reference it.
enum class Card : unsigned {Checking, Ready, Missing, Error};
struct Status {
    bool demo;
    bool far;
    Card card;
    bool meili=false;
    Card meiliCard=Card::Ready;
    bool namcha=false;
    Card namchaCard=Card::Checking;
    Card closeCard=Card::Checking;
    bool everest=false;
    Card everestCard=Card::Checking;
    int scene=Meili;
};
// Boot on the built-in Meili scene, independently of NVS or the TF card.
void init(bool nvsAvailable);
Status status();
void setDemo(bool enabled);
void select(bool far);
void selectMeili();
void selectNamcha();
void selectEverest();
void selectScene(int scene);
Card availability(int scene);
// Only the rendering task may change the active model between frames.
bool service(long long nowUs);
// On the rendering thread, keep the last displayed frame until service()
// has consumed the TF result and rebound all the scene pointers.
bool loading();
// Called on opening the picker, on the render thread.
void probe();
int lightTime(int day,int actualSecond,long long nowUs);
}
