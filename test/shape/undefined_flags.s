# The control of the check of the undefined flags
# (test/shape/check_undefined_flags.py).
#
# Each function whose name starts with read_ and names one flag reads that flag
# after an instruction that leaves it undefined.  The check must find each of
# them.  The functions read_defined_flags and read_sign_beside_end read only
# flags with a stated value, and the check must find nothing in them.  The
# rows of CONTROL in the check state the flags of each function.  No program
# links or runs this code.

    .text

# TZCNT gives CF a stated value, and BSF gives it none.  The two have the same
# bytes, so the read is a finding only below x86-64-v3.
    .globl read_carry_of_tzcnt
    .type read_carry_of_tzcnt, @function
read_carry_of_tzcnt:
    tzcntq %rdi, %rax
    setc %al
    ret

# A shift gives OF a stated value only for the count 1.
    .globl read_overflow_of_shift
    .type read_overflow_of_shift, @function
read_overflow_of_shift:
    shlq $3, %rdi
    seto %al
    ret

# A multiply gives only CF and OF a stated value.
    .globl read_sign_of_multiply
    .type read_sign_of_multiply, @function
read_sign_of_multiply:
    imulq %rsi, %rdi
    js 1f
    movl $1, %eax
1:  ret

# The ABI gives no flag across a call.
    .globl read_carry_after_call
    .type read_carry_after_call, @function
read_carry_after_call:
    cmpq %rsi, %rdi
    call *%rdx
    setc %al
    ret

# The cold part of a function gets the flags of its hot part.  The names are
# the names that GCC gives to the two parts of read_zero_in_cold_part().
    .section .text._Z22read_zero_in_cold_partv, "ax", @progbits
    .type _Z22read_zero_in_cold_partv, @function
_Z22read_zero_in_cold_partv:
    mulq %rsi
    jo .Lcold_part
    ret
    .section .text.unlikely._Z22read_zero_in_cold_partv, "ax", @progbits
    .type _Z22read_zero_in_cold_partv.cold, @function
_Z22read_zero_in_cold_partv.cold:
.Lcold_part:
    sete %al
    ret

# Each flag that this function reads has a stated value on each path.
    .text
    .globl read_defined_flags
    .type read_defined_flags, @function
read_defined_flags:
    imulq %rsi, %rdi
    jo 1f
    shrq $1, %rdi
    seto %al
    testq %rdi, %rdi
    js 1f
    movl $1, %eax
1:  ret

# The jump gives SF of the test to the read.  The call before the read does
# not return, so no path goes from it to the read.
    .globl read_sign_beside_end
    .type read_sign_beside_end, @function
read_sign_beside_end:
    testq %rsi, %rsi
    jne 1f
    call end_process
1:  js 2f
    movl $1, %eax
2:  ret

# A function that cannot return: it has no return and no jump out of it.
    .globl end_process
    .type end_process, @function
end_process:
1:  pause
    jmp 1b

    .section .note.GNU-stack, "", @progbits
