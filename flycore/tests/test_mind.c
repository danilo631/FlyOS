#include "mind.h"

#include <math.h>

static void test_deterministic_init(void)
{
    FlyMind *a = fly_mind_new(1234);
    FlyMind *b = fly_mind_new(1234);
    const double inputs[FLY_MIND_INPUTS] = { 0.25, 0.5, 0.75 };
    g_assert_cmpfloat_with_epsilon(fly_mind_predict(a, inputs),
                                   fly_mind_predict(b, inputs), 1e-12);
    fly_mind_free(a);
    fly_mind_free(b);
}

static void test_online_learning(void)
{
    FlyMind *mind = fly_mind_new(42);
    g_assert_cmpuint(fly_mind_samples(mind), ==, 0);

    const double low[FLY_MIND_INPUTS] = { 0.0, 0.0, 0.0 };
    const double high[FLY_MIND_INPUTS] = { 1.0, 1.0, 1.0 };

    for (int i = 0; i < 10000; i++) {
        fly_mind_train(mind, low, 0.0);
        fly_mind_train(mind, high, 1.0);
    }

    g_assert_cmpuint(fly_mind_samples(mind), ==, 20000);
    g_assert_cmpfloat(fly_mind_predict(mind, low), <, 0.25);
    g_assert_cmpfloat(fly_mind_predict(mind, high), >, 0.75);
    g_assert_cmpfloat(fly_mind_error(mind), <, 0.25);
    g_assert_true(isfinite(fly_mind_error(mind)));

    fly_mind_free(mind);
}

static void test_clamp_and_reset(void)
{
    FlyMind *mind = fly_mind_new(7);
    const double outside[FLY_MIND_INPUTS] = { -3.0, 4.0, 0.5 };
    double prediction = fly_mind_predict(mind, outside);
    g_assert_true(prediction >= 0.0 && prediction <= 1.0);

    fly_mind_train(mind, outside, 2.0);
    g_assert_cmpuint(fly_mind_samples(mind), ==, 1);

    fly_mind_reset(mind, 7);
    g_assert_cmpuint(fly_mind_samples(mind), ==, 0);
    g_assert_cmpfloat_with_epsilon(fly_mind_predict(mind, outside),
                                   prediction, 1e-12);
    fly_mind_free(mind);
}

int main(void)
{
    test_deterministic_init();
    test_online_learning();
    test_clamp_and_reset();
    g_print("test_mind: OK\n");
    return 0;
}
