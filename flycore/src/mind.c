/*
 * mind.c — implementação da rede neural local.
 *
 * Treinamento online por descida de gradiente (MSE + sigmoide). Os pesos são
 * pequenos e determinísticos por semente; o modelo aprende o padrão de carga
 * da máquina em que roda, sem dataset externo.
 */
#include "mind.h"

#include <math.h>
#include <string.h>

struct FlyMind {
    double w1[FLY_MIND_HIDDEN][FLY_MIND_INPUTS];
    double b1[FLY_MIND_HIDDEN];
    double w2[FLY_MIND_HIDDEN];
    double b2;
    double hidden[FLY_MIND_HIDDEN];
    double error_ema;
    guint64 samples;
};

static guint32 next_rand(guint32 *state)
{
    guint32 x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x ? x : 0x9e3779b9u;
    return *state;
}

static double rand_weight(guint32 *state, double scale)
{
    double unit = (double)(next_rand(state) % 2001) / 1000.0 - 1.0;
    return unit * scale;
}

static double clamp01(double value)
{
    if (value < 0.0)
        return 0.0;
    if (value > 1.0)
        return 1.0;
    return value;
}

static double sigmoid(double value)
{
    if (value >= 0.0)
        return 1.0 / (1.0 + exp(-value));
    double e = exp(value);
    return e / (1.0 + e);
}

static double forward(FlyMind *mind, const double inputs[FLY_MIND_INPUTS])
{
    for (int h = 0; h < FLY_MIND_HIDDEN; h++) {
        double z = mind->b1[h];
        for (int i = 0; i < FLY_MIND_INPUTS; i++)
            z += mind->w1[h][i] * inputs[i];
        mind->hidden[h] = tanh(z);
    }
    double z = mind->b2;
    for (int h = 0; h < FLY_MIND_HIDDEN; h++)
        z += mind->w2[h] * mind->hidden[h];
    return sigmoid(z);
}

static void init_weights(FlyMind *mind, guint32 seed)
{
    guint32 state = seed ? seed : 0x12345678u;
    for (int h = 0; h < FLY_MIND_HIDDEN; h++) {
        mind->b1[h] = rand_weight(&state, 0.1);
        for (int i = 0; i < FLY_MIND_INPUTS; i++)
            mind->w1[h][i] = rand_weight(&state, 0.5);
        mind->w2[h] = rand_weight(&state, 0.5);
    }
    mind->b2 = rand_weight(&state, 0.1);
    mind->error_ema = 1.0;
    mind->samples = 0;
}

FlyMind *fly_mind_new(guint32 seed)
{
    FlyMind *mind = g_new0(FlyMind, 1);
    init_weights(mind, seed);
    return mind;
}

void fly_mind_free(FlyMind *mind)
{
    g_free(mind);
}

double fly_mind_predict(FlyMind *mind, const double inputs[FLY_MIND_INPUTS])
{
    if (!mind || !inputs)
        return 0.0;
    double normalized[FLY_MIND_INPUTS];
    for (int i = 0; i < FLY_MIND_INPUTS; i++)
        normalized[i] = clamp01(inputs[i]);
    return forward(mind, normalized);
}

double fly_mind_train(FlyMind *mind, const double inputs[FLY_MIND_INPUTS],
                      double target)
{
    if (!mind || !inputs)
        return 0.0;

    double normalized[FLY_MIND_INPUTS];
    for (int i = 0; i < FLY_MIND_INPUTS; i++)
        normalized[i] = clamp01(inputs[i]);
    target = clamp01(target);

    const double learning_rate = 0.08;
    double output = forward(mind, normalized);
    double error = output - target;
    double delta_out = error * output * (1.0 - output);

    double old_w2[FLY_MIND_HIDDEN];
    for (int h = 0; h < FLY_MIND_HIDDEN; h++)
        old_w2[h] = mind->w2[h];
    for (int h = 0; h < FLY_MIND_HIDDEN; h++)
        mind->w2[h] -= learning_rate * delta_out * mind->hidden[h];
    mind->b2 -= learning_rate * delta_out;

    for (int h = 0; h < FLY_MIND_HIDDEN; h++) {
        double delta = delta_out * old_w2[h] *
                       (1.0 - mind->hidden[h] * mind->hidden[h]);
        for (int i = 0; i < FLY_MIND_INPUTS; i++)
            mind->w1[h][i] -= learning_rate * delta * normalized[i];
        mind->b1[h] -= learning_rate * delta;
    }

    mind->error_ema = 0.9 * mind->error_ema + 0.1 * fabs(error);
    mind->samples++;
    return output;
}

guint64 fly_mind_samples(FlyMind *mind)
{
    return mind ? mind->samples : 0;
}

double fly_mind_error(FlyMind *mind)
{
    return mind ? mind->error_ema : 1.0;
}

void fly_mind_reset(FlyMind *mind, guint32 seed)
{
    if (!mind)
        return;
    memset(mind->w1, 0, sizeof mind->w1);
    memset(mind->b1, 0, sizeof mind->b1);
    memset(mind->w2, 0, sizeof mind->w2);
    memset(mind->hidden, 0, sizeof mind->hidden);
    init_weights(mind, seed);
}
