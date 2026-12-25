"""Regression checks for deterministic input to the local xemu harness."""
import unittest

from xemu_capture import Remote, clock_state_profile, neutral_keyboard


class ClockRemote:
    pin_clock_read = Remote.pin_clock_read
    READ = 0x00190B05
    TICK = 0x8003A89C

    def __init__(self, interrupted=False, nested=False):
        self.eip = self.READ
        self.esp = 0xD0031C40
        self.eax = self.TICK
        self.interrupted = interrupted
        self.nested = nested
        self.writes = []
        self.returns = 0

    def registers(self):
        data = bytearray(40)
        data[0:4] = self.eax.to_bytes(4, "little")
        data[16:20] = self.esp.to_bytes(4, "little")
        data[32:36] = self.eip.to_bytes(4, "little")
        return bytes(data)

    def request(self, command):
        if command != "g":
            raise AssertionError(command)
        return self.registers().hex()

    def write_word(self, address, value):
        if address != self.TICK:
            raise AssertionError(address)
        self.writes.append(value)

    def resume(self, command):
        if command != "s":
            raise AssertionError(command)
        if self.interrupted:
            self.interrupted = False
            self.eip = 0x80030E4C
        else:
            self.eip = self.READ + 2
            self.eax = self.writes[-1]

    def stop(self, address):
        if address != self.READ:
            raise AssertionError(address)
        self.eip = address
        self.returns += 1
        if self.nested:
            self.esp -= 4
        return self.registers()


class CaptureInputTest(unittest.TestCase):
    def test_clock_read_retries_after_interrupt(self):
        remote = ClockRemote(interrupted=True)
        remote.pin_clock_read(remote.TICK, 10000)
        self.assertEqual(remote.writes, [10000, 10000])
        self.assertEqual(remote.returns, 1)
        self.assertEqual(remote.eax, 10000)

    def test_clock_read_rejects_a_nested_call(self):
        remote = ClockRemote(interrupted=True, nested=True)
        with self.assertRaisesRegex(ValueError, "Nested clock call"):
            remote.pin_clock_read(remote.TICK, 10000)

    def test_keyboard_map_is_replaced_in_temporary_profile(self):
        profile = ("[input]\nauto_bind=false\n"
                   "[input.keyboard_controller_scancode_map]\na=4\n"
                   "[sys.files]\nhdd_path='x'\n")
        result = neutral_keyboard(profile)
        self.assertIn("a = 0\n", result)
        self.assertNotIn("a=4\n", result)
        self.assertIn("[sys.files]\nhdd_path='x'\n", result)
        self.assertEqual(neutral_keyboard(result), result)

    def test_clock_state_profile_uses_private_disk_and_eeprom(self):
        profile = "[sys.files]\nhdd_path='original.qcow2'\neeprom_path='original.bin'\n"
        result = clock_state_profile(profile, r"C:\temp dir\boot.eeprom")
        self.assertEqual(result, '[sys.files]\nhdd_path = ""\n'
                                 'eeprom_path = "C:\\\\temp dir\\\\boot.eeprom"\n')


if __name__ == "__main__":
    unittest.main()
