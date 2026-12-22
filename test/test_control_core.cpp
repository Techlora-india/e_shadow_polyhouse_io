#include "ControlCore.h"

#include <cassert>
#include <cmath>
#include <limits>

using polyhouse::PidConfig;
using polyhouse::PidController;

int main() {
  const PidConfig proportional{10.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, 0.0f};
  PidController cooling(proportional);
  PidController humidifying(proportional);
  float output = -1.0f;

  assert(cooling.update(2.0f, 28.0f, 1.0f, output));
  assert(output > 0.0f);
  assert(cooling.update(-2.0f, 22.0f, 1.0f, output));
  assert(output == 0.0f);

  assert(humidifying.update(3.0f, 57.0f, 1.0f, output));
  assert(output > 0.0f);
  assert(humidifying.update(-3.0f, 63.0f, 1.0f, output));
  assert(output == 0.0f);

  const PidConfig integral{0.0f, 1.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f};
  PidController bounded(integral);
  for (int i = 0; i < 100; ++i) {
    assert(bounded.update(5.0f, 20.0f, 1.0f, output));
  }
  assert(output == 10.0f);
  assert(bounded.update(-1.0f, 20.0f, 1.0f, output));
  assert(output < 10.0f);

  assert(!bounded.update(1.0f, 20.0f, 0.0f, output));
  assert(output == 0.0f);
  assert(!bounded.update(std::numeric_limits<float>::quiet_NaN(), 20.0f,
                         1.0f, output));
  assert(output == 0.0f);

  const PidConfig invalid_config{1.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f};
  assert(!PidController(invalid_config).update(1.0f, 0.0f, 1.0f, output));
  return 0;
}