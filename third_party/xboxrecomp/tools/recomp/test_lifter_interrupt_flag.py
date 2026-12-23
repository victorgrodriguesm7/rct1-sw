import unittest

from .disasm import BasicBlock, Disassembler
from .lifter import Lifter, lift_basic_block


class InterruptFlagLifterTest(unittest.TestCase):
    def test_sti_releases_only_after_the_following_instruction(self):
        for following in ("89c6", "53", "90"):  # mov esi,eax; push ebx; nop
            with self.subTest(following=following):
                code = bytes.fromhex("fafb" + following)
                insns = Disassembler().disassemble_function(code, 0, len(code))
                lifter = Lifter()
                statements, _ = lift_basic_block(lifter, BasicBlock(0, insns))
                self.assertEqual(lifter.unimplemented, {})
                self.assertEqual(statements, [
                    "xbox_Cli();",
                    "xbox_Sti();",
                    *lifter.lift_instruction(insns[2]),
                    "xbox_EndStiShadow();",
                ])

    def test_unhandled_shadow_fails_explicitly(self):
        code = bytes.fromhex("fbc3")  # sti; ret
        insns = Disassembler().disassemble_function(code, 0, len(code))
        lifter = Lifter()
        lift_basic_block(lifter, BasicBlock(0, insns))
        self.assertEqual(lifter.unimplemented, {"sti shadow": [0]})
