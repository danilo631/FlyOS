/*
 * mind.h — rede neural local pequena e determinística do FlyOS.
 *
 * O modelo é um perceptron de uma camada oculta (3 entradas, 4 neurônios
 * tanh, 1 saída sigmoide) treinado online com dados reais de /proc. Não há
 * pesos pré-treinados, telemetria ou chamada de rede. O objetivo é prever a
 * utilização de CPU no próximo intervalo e sugerir um perfil de energia.
 */
#ifndef FLYCORE_MIND_H
#define FLYCORE_MIND_H

#include <glib.h>

#define FLY_MIND_INPUTS 3
#define FLY_MIND_HIDDEN 4

typedef struct FlyMind FlyMind;

FlyMind *fly_mind_new(guint32 seed);
void fly_mind_free(FlyMind *mind);

/* Entradas e alvo são normalizados em [0,1]. Retorna a saída em [0,1]. */
double fly_mind_predict(FlyMind *mind, const double inputs[FLY_MIND_INPUTS]);
double fly_mind_train(FlyMind *mind, const double inputs[FLY_MIND_INPUTS],
                      double target);

guint64 fly_mind_samples(FlyMind *mind);
double fly_mind_error(FlyMind *mind);
void fly_mind_reset(FlyMind *mind, guint32 seed);

#endif /* FLYCORE_MIND_H */
