// Scalar integer/FP register conversions, including the display-size path.
.text

.global s_scvtf
.type s_scvtf, %function
s_scvtf:
  fmov s1, w0
  movi v0.16b, #0xff
  scvtf s0, s1
  ret
.size s_scvtf, .-s_scvtf

.global s_ucvtf
.type s_ucvtf, %function
s_ucvtf:
  fmov s0, w0
  ucvtf s0, s0
  ret
.size s_ucvtf, .-s_ucvtf

.global d_scvtf
.type d_scvtf, %function
d_scvtf:
  fmov d0, x0
  scvtf d0, d0
  ret
.size d_scvtf, .-d_scvtf

.global d_ucvtf
.type d_ucvtf, %function
d_ucvtf:
  fmov d0, x0
  ucvtf d0, d0
  ret
.size d_ucvtf, .-d_ucvtf

.global s_scvtf_fixed
.type s_scvtf_fixed, %function
s_scvtf_fixed:
  fmov s0, w0
  scvtf s0, s0, #8
  ret
.size s_scvtf_fixed, .-s_scvtf_fixed

.global d_ucvtf_fixed
.type d_ucvtf_fixed, %function
d_ucvtf_fixed:
  fmov d0, x0
  ucvtf d0, d0, #16
  ret
.size d_ucvtf_fixed, .-d_ucvtf_fixed

.global gp_scvtf_fixed
.type gp_scvtf_fixed, %function
gp_scvtf_fixed:
  scvtf s0, w0, #8
  ret
.size gp_scvtf_fixed, .-gp_scvtf_fixed

.global gp_ucvtf_fixed
.type gp_ucvtf_fixed, %function
gp_ucvtf_fixed:
  ucvtf d0, x0, #16
  ret
.size gp_ucvtf_fixed, .-gp_ucvtf_fixed

.global s_fcvtzs
.type s_fcvtzs, %function
s_fcvtzs:
  fmov s0, w0
  fcvtzs s0, s0
  ret
.size s_fcvtzs, .-s_fcvtzs

.global s_fcvtzu
.type s_fcvtzu, %function
s_fcvtzu:
  fmov s0, w0
  fcvtzu s0, s0
  ret
.size s_fcvtzu, .-s_fcvtzu

.global s_fcvtms
.type s_fcvtms, %function
s_fcvtms:
  fmov s0, w0
  fcvtms s0, s0
  ret
.size s_fcvtms, .-s_fcvtms

.global s_fcvtmu
.type s_fcvtmu, %function
s_fcvtmu:
  fmov s0, w0
  fcvtmu s0, s0
  ret
.size s_fcvtmu, .-s_fcvtmu

.global s_fcvtps
.type s_fcvtps, %function
s_fcvtps:
  fmov s0, w0
  fcvtps s0, s0
  ret
.size s_fcvtps, .-s_fcvtps

.global s_fcvtpu
.type s_fcvtpu, %function
s_fcvtpu:
  fmov s0, w0
  fcvtpu s0, s0
  ret
.size s_fcvtpu, .-s_fcvtpu

.global s_fcvtas
.type s_fcvtas, %function
s_fcvtas:
  fmov s0, w0
  fcvtas s0, s0
  ret
.size s_fcvtas, .-s_fcvtas

.global s_fcvtau
.type s_fcvtau, %function
s_fcvtau:
  fmov s0, w0
  fcvtau s0, s0
  ret
.size s_fcvtau, .-s_fcvtau

.global s_fcvtns
.type s_fcvtns, %function
s_fcvtns:
  fmov s0, w0
  fcvtns s0, s0
  ret
.size s_fcvtns, .-s_fcvtns

.global s_fcvtnu
.type s_fcvtnu, %function
s_fcvtnu:
  fmov s0, w0
  fcvtnu s0, s0
  ret
.size s_fcvtnu, .-s_fcvtnu

.global d_fcvtzs
.type d_fcvtzs, %function
d_fcvtzs:
  fmov d0, x0
  fcvtzs d0, d0
  ret
.size d_fcvtzs, .-d_fcvtzs

.global d_fcvtzu
.type d_fcvtzu, %function
d_fcvtzu:
  fmov d0, x0
  fcvtzu d0, d0
  ret
.size d_fcvtzu, .-d_fcvtzu

.global d_fcvtms
.type d_fcvtms, %function
d_fcvtms:
  fmov d0, x0
  fcvtms d0, d0
  ret
.size d_fcvtms, .-d_fcvtms

.global d_fcvtmu
.type d_fcvtmu, %function
d_fcvtmu:
  fmov d0, x0
  fcvtmu d0, d0
  ret
.size d_fcvtmu, .-d_fcvtmu

.global d_fcvtps
.type d_fcvtps, %function
d_fcvtps:
  fmov d0, x0
  fcvtps d0, d0
  ret
.size d_fcvtps, .-d_fcvtps

.global d_fcvtpu
.type d_fcvtpu, %function
d_fcvtpu:
  fmov d0, x0
  fcvtpu d0, d0
  ret
.size d_fcvtpu, .-d_fcvtpu

.global d_fcvtas
.type d_fcvtas, %function
d_fcvtas:
  fmov d0, x0
  fcvtas d0, d0
  ret
.size d_fcvtas, .-d_fcvtas

.global d_fcvtau
.type d_fcvtau, %function
d_fcvtau:
  fmov d0, x0
  fcvtau d0, d0
  ret
.size d_fcvtau, .-d_fcvtau

.global d_fcvtns
.type d_fcvtns, %function
d_fcvtns:
  fmov d0, x0
  fcvtns d0, d0
  ret
.size d_fcvtns, .-d_fcvtns

.global d_fcvtnu
.type d_fcvtnu, %function
d_fcvtnu:
  fmov d0, x0
  fcvtnu d0, d0
  ret
.size d_fcvtnu, .-d_fcvtnu

.global s_fcvtzs_fixed
.type s_fcvtzs_fixed, %function
s_fcvtzs_fixed:
  fmov s0, w0
  fcvtzs s0, s0, #8
  ret
.size s_fcvtzs_fixed, .-s_fcvtzs_fixed

.global gp_s_fcvtzs_fixed
.type gp_s_fcvtzs_fixed, %function
gp_s_fcvtzs_fixed:
  fmov s0, w0
  fcvtzs w0, s0, #8
  ret
.size gp_s_fcvtzs_fixed, .-gp_s_fcvtzs_fixed

.global s_fcvtzu_fixed
.type s_fcvtzu_fixed, %function
s_fcvtzu_fixed:
  fmov s0, w0
  fcvtzu s0, s0, #8
  ret
.size s_fcvtzu_fixed, .-s_fcvtzu_fixed

.global gp_s_fcvtzu_fixed
.type gp_s_fcvtzu_fixed, %function
gp_s_fcvtzu_fixed:
  fmov s0, w0
  fcvtzu w0, s0, #8
  ret
.size gp_s_fcvtzu_fixed, .-gp_s_fcvtzu_fixed

.global d_fcvtzs_fixed
.type d_fcvtzs_fixed, %function
d_fcvtzs_fixed:
  fmov d0, x0
  fcvtzs d0, d0, #8
  ret
.size d_fcvtzs_fixed, .-d_fcvtzs_fixed

.global gp_d_fcvtzs_fixed
.type gp_d_fcvtzs_fixed, %function
gp_d_fcvtzs_fixed:
  fmov d0, x0
  fcvtzs x0, d0, #8
  ret
.size gp_d_fcvtzs_fixed, .-gp_d_fcvtzs_fixed

.global d_fcvtzu_fixed
.type d_fcvtzu_fixed, %function
d_fcvtzu_fixed:
  fmov d0, x0
  fcvtzu d0, d0, #8
  ret
.size d_fcvtzu_fixed, .-d_fcvtzu_fixed

.global gp_d_fcvtzu_fixed
.type gp_d_fcvtzu_fixed, %function
gp_d_fcvtzu_fixed:
  fmov d0, x0
  fcvtzu x0, d0, #8
  ret
.size gp_d_fcvtzu_fixed, .-gp_d_fcvtzu_fixed
