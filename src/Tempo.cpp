/**
 * @file Tempo.cpp
 * @author Nicolas Fourgheon
 * @page https://github.com/boby15000/Tempo
 * @brief Tempo est une bibliothèque qui vise à fournir une fonctionnalité de délai non bloquante.
 * @version v1.8.0
 * @date 2023-05-24
 */

#include "Tempo.h"
#include <Arduino.h>

/**
 * @brief Constructeur de la classe Tempo.
 */
Tempo::Tempo() {}

/**
 * @brief Initialise les paramètres de la tempo sans la démarrer.
 * @param value Durée souhaitée.
 * @param unite Unité de temps.
 * @param autoRestart Si vrai, la tempo redémarre automatiquement après la fin.
 */
void Tempo::Init(unsigned long value, BaseTemps unite, bool autoRestart) {
    tempo.unite = unite;
    tempo.duration = this->ConversionUnite(unite, value);
    tempo.autoRestart = autoRestart;
    tempo.state = State::IDLE;
    tempo.elapsedSec = 0;
    tempo.endPending = false;
}

/**
 * @brief Démarre ou redémarre la tempo si elle n’est pas active.
 * @param value Durée (en fonction de l’unité choisie). 0 = garde la configuration précédente.
 * @param unite Unité de temps utilisée (ignorée si value == 0).
 * @param autoRestart Si vrai, la tempo redémarre automatiquement après la fin (ignoré si value == 0,
 *                    pour ne pas écraser silencieusement l’autoRestart en cours lors d’une reprise).
 */
void Tempo::Start(unsigned long value, BaseTemps unite, bool autoRestart) {
    if (tempo.state == State::RUNNING) return;

    bool resuming = (tempo.state == State::PAUSED);
    if (value > 0) {
        this->Init(value, unite, autoRestart);
        resuming = false;
    }

    if (!resuming) {
        this->ReStart();
        return;
    }

    // Reprise après Pause()
    if (this->IsLong()) tempo.depart = this->Now() - tempo.remainingAtPause; // remainingAtPause = ms entamées de la seconde en cours
    else                tempo.depart = this->Now() - (tempo.duration - tempo.remainingAtPause);
    tempo.state = State::RUNNING;
}

/**
 * @brief Redémarre la tempo depuis le début avec les mêmes paramètres.
 */
void Tempo::ReStart() {
    tempo.depart = this->Now();
    tempo.elapsedSec = 0;
    tempo.endPending = false;
    tempo.state = State::RUNNING;
}

/**
 * @brief Met en pause la tempo et sauvegarde le temps restant.
 */
void Tempo::Pause() {
    if (tempo.state != State::RUNNING) return;

    if (this->IsLong()) {
        this->Accumulate();
        tempo.remainingAtPause = this->Now() - tempo.depart; // < 1000 ms après Accumulate()
    } else {
        unsigned long elapsed = this->Now() - tempo.depart;
        tempo.remainingAtPause = (elapsed >= tempo.duration) ? 0 : (tempo.duration - elapsed);
    }
    tempo.state = State::PAUSED;
}

/**
 * @brief Arrête totalement la tempo et réinitialise les paramètres internes.
 */
void Tempo::Stop() {
    tempo.state = State::IDLE;
    tempo.depart = 0;
    tempo.remainingAtPause = 0;
    tempo.elapsedSec = 0;
    tempo.endPending = false;
}

/**
 * @brief Définit une fonction callback appelée automatiquement à la fin de la tempo.
 * @param cb Fonction à appeler en fin de tempo.
 */
void Tempo::OnEnd(Callback cb) {
    onEndCallback = cb;
}

/**
 * @brief Met à jour l'état de la tempo. Doit être appelée régulièrement dans loop()
 *        (au moins une fois tous les ~49,7 jours pour une tempo longue).
 */
void Tempo::Update() {
    if (tempo.state != State::RUNNING) return;

    if (this->IsLong()) {
        this->Accumulate();
        if (tempo.elapsedSec < tempo.duration) return;
    } else {
        unsigned long elapsed = this->Now() - tempo.depart;
        if (elapsed < tempo.duration) return;
    }

    tempo.state = State::EXPIRED;
    if (onEndCallback != nullptr) onEndCallback();
    if (tempo.autoRestart) {
        // La tempo repart aussitôt (état RUNNING) : on mémorise la fin de cycle pour que IsEnd() la voie
        this->ReStart();
        tempo.endPending = true;
    }
}

/**
 * @brief Indique si la tempo est active.
 * @return true si active, false sinon.
 */
bool Tempo::IsStart() const {
    return tempo.state == State::RUNNING;
}

/**
 * @brief Indique si la tempo est en pause.
 * @return true si en pause, false sinon.
 */
bool Tempo::IsPause() const {
    return tempo.state == State::PAUSED;
}

/**
 * @brief Vérifie si la tempo est terminée. Met à jour l’état.
 * @return true si terminée.
 */
bool Tempo::IsEnd() {
    this->Update();
    if (tempo.endPending) {
        tempo.endPending = false; // fin de cycle consommée : true une seule fois par cycle
        return true;
    }
    return tempo.state == State::EXPIRED;
}

/**
 * @brief Retourne le temps restant avant la fin de la tempo.
 * @return Temps restant (millisecondes ou microsecondes selon l’unité), saturé à la valeur max
 *         d'un unsigned long (~49,7 jours) pour une tempo longue -- utiliser GetTimeSec() dans ce cas.
 */
unsigned long Tempo::GetTime() {
    this->Update();
    if (this->IsLong()) return this->RemainingMillisLong();

    switch (tempo.state) {
        case State::RUNNING: {
            unsigned long elapsed = this->Now() - tempo.depart;
            return (elapsed >= tempo.duration) ? 0 : (tempo.duration - elapsed);
        }
        case State::PAUSED:  return tempo.remainingAtPause;
        case State::EXPIRED: return 0;
        default:              return tempo.duration; // IDLE : durée configurée, pas encore démarrée
    }
}

/**
 * @brief Retourne le temps restant avant la fin de la tempo, en secondes (arrondi à la seconde supérieure).
 * @return Temps restant en secondes.
 */
unsigned long Tempo::GetTimeSec() {
    this->Update();
    if (!this->IsLong()) {
        unsigned long reste = this->GetTime();
        unsigned long parSeconde = (tempo.unite == MICRO) ? 1000000UL : 1000UL;
        return reste / parSeconde + ((reste % parSeconde) ? 1 : 0);
    }

    switch (tempo.state) {
        case State::EXPIRED: return 0;
        case State::IDLE:    return tempo.duration;
        default:             return (tempo.elapsedSec >= tempo.duration) ? 0 : (tempo.duration - tempo.elapsedSec);
    }
}

/**
 * @brief Convertit la durée selon l’unité en microsecondes, millisecondes, ou secondes (tempo longue).
 * @param unite Unité de base.
 * @param seuil Valeur à convertir.
 * @return Valeur convertie.
 */
unsigned long Tempo::ConversionUnite(BaseTemps unite, unsigned long seuil) const {
    switch (unite) {
        case SECONDE: return seuil;
        case MINUTE:  return (seuil * 60UL);
        case HEURE:   return (seuil * 3600UL);
        default:      return seuil;
    }
}

/**
 * @brief Horodatage courant dans l’unité interne de la tempo (micros() ou millis()).
 */
unsigned long Tempo::Now() const {
    return (tempo.unite == MICRO) ? micros() : millis();
}

/**
 * @brief Indique si la tempo est décomptée en secondes (unités SECONDE, MINUTE, HEURE).
 */
bool Tempo::IsLong() const {
    return tempo.unite == SECONDE || tempo.unite == MINUTE || tempo.unite == HEURE;
}

/**
 * @brief Tempo longue : transfère les secondes entières écoulées depuis `depart` vers `elapsedSec`,
 *        en conservant les millisecondes entamées (aucune dérive).
 */
void Tempo::Accumulate() {
    unsigned long secondes = (this->Now() - tempo.depart) / 1000UL;
    tempo.elapsedSec += secondes;
    tempo.depart += secondes * 1000UL;
}

/**
 * @brief Tempo longue : temps restant en millisecondes, saturé à la valeur max d'un unsigned long.
 */
unsigned long Tempo::RemainingMillisLong() const {
    unsigned long entame;
    switch (tempo.state) {
        case State::EXPIRED: return 0;
        case State::IDLE:    entame = 0; break;
        case State::PAUSED:  entame = tempo.remainingAtPause; break;
        default:             entame = this->Now() - tempo.depart; break;
    }
    if (tempo.state != State::IDLE && tempo.elapsedSec >= tempo.duration) return 0;

    unsigned long resteSec = (tempo.state == State::IDLE) ? tempo.duration : (tempo.duration - tempo.elapsedSec);
    uint64_t resteMs = (uint64_t)resteSec * 1000ULL - entame;
    return (resteMs > 0xFFFFFFFFULL) ? 0xFFFFFFFFUL : (unsigned long)resteMs;
}
