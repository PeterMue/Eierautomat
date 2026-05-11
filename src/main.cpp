#include <Arduino.h>

#include "Display.h"
#include "coin/CoinAcceptor.h"
#include "config.h"
#include "debug.h"
#include "dispenser/Dispensers.h"
#include "motor/Motor.h"
#include "motor/Motorshield.h"

Storage *storage;
Dispensers *dispensers;
CoinAcceptor *coinAcceptor;
Display *display;
EasyLed *errorLed;

enum State { IDLE, AWAITING_PAYMENT, DISPENSING, EMPTY, OUT_OF_ORDER } state;

void setup() {
    Serial.begin(9600);

    # ifdef CLEAR_EEPROM
    Serial.println("Clearing EEPROM... (may take a while)");
    for (uint16_t i = 0 ; i < EEPROM.length() ; i++) {
        EEPROM.write(i, 0xFF);
    }
    #endif

    // initialization must happen here, otherwise something strange happens
    storage = Storage::instance;
    dispensers = Dispensers::instance;
    coinAcceptor = CoinAcceptor::instance;
    display = Display::instance;

    errorLed = new EasyLed(ERROR_LED_PIN, EasyLed::ActiveLevel::Low);

    display->begin();
    display->setText("\nBetriebsbereit");
    coinAcceptor->begin();
    dispensers->begin();
    state = IDLE;
    Debug::stateTransition("(none)", state, "Initialization complete");
}

Dispenser *activeDispenser = nullptr;

void loop() {
    display->loop();
    coinAcceptor->loop();
    dispensers->loop();

    unsigned int balance = coinAcceptor->getBalance();
    const unsigned int price = storage->price.get();

    switch (state) {
        case IDLE:
            coinAcceptor->enable();
            errorLed->off();
            display->setText("\nBetriebsbereit");
            if (!dispensers->ready()) {
                state = dispensers->empty() ? EMPTY : OUT_OF_ORDER;
                Debug::stateTransition("IDLE", state, "Dispenser not ready");
            } else if (balance > 0) {
                state = AWAITING_PAYMENT;
                Debug::stateTransition("IDLE", state, "Balance > 0 (" + String(balance / 100.0) + " EUR)");
            }
            break;
        case AWAITING_PAYMENT:
            coinAcceptor->enable();
            errorLed->off();
            display->setText("Guthaben: \n" + String(balance / 100.0) + " EUR");
            if (!dispensers->ready()) {
                state = OUT_OF_ORDER;
                Debug::stateTransition("AWAITING_PAYMENT", state, "Dispenser not ready");
            } else if (balance >= price) {
                if (coinAcceptor->withdraw(price)) {
                    activeDispenser = dispensers->dispense();
                    state = DISPENSING;
                    Debug::stateTransition("AWAITING_PAYMENT", state, "Withdraw successful");
                    Debug::log("Dispensing item on: " + String(nullptr == activeDispenser ? "<nullptr>" : activeDispenser->getInfo().id));
                }
            } else if(balance <= 0) {
                state = IDLE;
                Debug::stateTransition("AWAITING_PAYMENT", state, "Balance <= 0");
            }
            break;
        case DISPENSING:
            errorLed->off();
            coinAcceptor->disable();
            if (activeDispenser == nullptr) {
                state = OUT_OF_ORDER;
                Debug::stateTransition("DISPENSING", state, "activeDispenser == nullptr");
            } else {
                switch (activeDispenser->getState()) {
                    case Dispenser::IDLE:
                        state = IDLE;
                        Debug::stateTransition("DISPENSING", state, "Dispenser completed");
                        activeDispenser = nullptr;
                        dispensers->swap();
                        storage->sold.set(storage->sold.get() + 1);
                        storage->total.set(storage->total.get() + 1);
                        Debug::log("Sold items: " + String(storage->sold.get()) + " (" + String(storage->total.get()) + " total)");
                        break;
                    case Dispenser::DISPENSE:
                    case Dispenser::RECOVER:
                    case Dispenser::RETURN:
                        display->setText("\nWarenausgabe");
                        break;
                    case Dispenser::REMOVAL:
                        display->setText("\nEntnahme");
                        break;
                    case Dispenser::ERROR:
                        Debug::log("Error dispensing!");
                        if(dispensers->ready()) {
                            dispensers->swap();
                            activeDispenser = dispensers->dispense();
                            state = DISPENSING;
                            break;
                        }
                    default:
                        state = OUT_OF_ORDER;
                        Debug::stateTransition("DISPENSING", state, "Dispenser error");
                        break;
                }
                if(nullptr != activeDispenser && activeDispenser->getState() == Dispenser::REMOVAL) {
                    display->enableProgressIndicator();
                } else {
                    display->disableProgressIndicator();
                }
            }
            break;
        case EMPTY:
            errorLed->on();
            coinAcceptor->disable();
            display->setText("\nLeer");
            if (dispensers->ready()) {
                state = IDLE;
                Debug::stateTransition("EMPTY", state, "Dispenser ready");
            } else if (!dispensers->empty()) {
                state = OUT_OF_ORDER;
                Debug::stateTransition("EMPTY", state, "Dispenser not empty");
            }
            break;
        case OUT_OF_ORDER:
        default:
            errorLed->on();
            coinAcceptor->disable();
            display->setText("Ausser Betrieb\n+49 171 9422292");
            if (dispensers->ready()) {
                state = IDLE;
                Debug::stateTransition("OUT_OF_ORDER", state, "Dispenser ready");
            } else if (dispensers->empty()) {
                state = EMPTY;
                Debug::stateTransition("OUT_OF_ORDER", state, "Dispenser empty");
            }
            break;
    };
}