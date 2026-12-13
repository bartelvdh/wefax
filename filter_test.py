#!/usr/bin/env python3
# -*- coding: utf-8 -*-

#
# SPDX-License-Identifier: GPL-3.0
#
# GNU Radio Python Flow Graph
# Title: wefax
# GNU Radio version: 3.8.5.0

from gnuradio import analog
import math
from gnuradio import blocks
from gnuradio import digital
from gnuradio import filter
from gnuradio.filter import firdes
from gnuradio import gr
import sys
import signal
from argparse import ArgumentParser
from gnuradio.eng_arg import eng_float, intx
from gnuradio import eng_notation



        ##################################################
        # Variables
        ##################################################
samp_rate = samp_rate = 288000
Second_samp_rate = Second_samp_rate = 7200

        ##################################################
        # Blocks
        ##################################################
interpolation = 1 
decimation = 40
beta = 7.0
halfband = 0.5
#fractional_bw=0.45
fractional_bw=0.4
rate = float(interpolation) / float(decimation)
trans_width = rate*(halfband - fractional_bw)
mid_transition_band = rate*halfband - trans_width / 2.0


arr =    firdes.low_pass( 1, samp_rate/40, 1400, 100, firdes.WIN_HAMMING, 6.76)
taps = filter.firdes.low_pass(interpolation,                     # gain
                                  interpolation,                     # Fs
                                  mid_transition_band,               # trans mid point
                                  trans_width,                       # transition width
                                  filter.firdes.WIN_KAISER,
                                  beta)                              # beta
taps2 = filter.firdes.low_pass(interpolation,                     # gain
                                  288000,                     # Fs
                                  2750,               # trans mid point
                                  1500,                       # transition width
                                  filter.firdes.WIN_KAISER,
                                  beta)                              # beta
x = len(arr)
print("length :",x)
print(arr)


x = len(taps2)
print("length :",x)
print(taps2)
