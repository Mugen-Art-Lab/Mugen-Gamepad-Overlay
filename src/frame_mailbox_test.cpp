// SPDX-FileCopyrightText: 2026 Mugen Art Lab
// SPDX-License-Identifier: GPL-2.0-or-later
#include "frame_mailbox.hpp"
#include <iostream>
namespace { struct Frame { int value = 0; }; }
int main()
{
    mugen::LatestFrame<Frame> mailbox;
    Frame producer{}, consumer{};
    if (mailbox.try_take(consumer) != mugen::TakeFrame::Empty) return 1;
    producer.value = 1; mailbox.publish(producer);
    producer.value = 2; mailbox.publish(producer);
    if (mailbox.try_take(consumer) != mugen::TakeFrame::Taken || consumer.value != 2) return 2;
    if (mailbox.try_take(consumer) != mugen::TakeFrame::Empty) return 3;
    producer.value = 3; mailbox.publish(producer);
    if (mailbox.try_take(consumer) != mugen::TakeFrame::Taken || consumer.value != 3) return 4;
    return 0;
}
