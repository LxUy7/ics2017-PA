# ICS2017 Programming Assignment

This repository contains my implementation of the 2017 programming assignments for Nanjing University's Introduction to Computer Systems course. The assignments build a small computer system to show how a program runs, from the CPU executing instructions to an operating system loading applications and handling their system calls. A port of *The Legend of Sword and Fairy* (仙剑奇侠传) is one of the applications used in the course.

**I completed every stage of the ICS2017 PA, from PA0 through PA5, including the optional PA5.**

| Stage | Topic | Status |
| --- | --- | --- |
| PA0 | Development environment setup | Completed |
| PA1 | The simplest computer and its debugger | Completed |
| PA2 | The von Neumann computer system | Completed |
| PA3 | Exceptional control flow | Completed |
| PA4 | Time-sharing and multitasking | Completed |
| PA5 | Programs and performance (optional) | Completed |

For the guide of this programming assignment,
refer to http://nju-ics.gitbooks.io/ics2017-programming-assignment/content/

To initialize, run
```bash
bash init.sh
```

## System components

* **NEMU** emulates a teaching subset of x86, including the CPU, memory, and devices such as the keyboard and display. [NEMU source](https://github.com/NJU-ProjectN/nemu)
* **Nexus-AM** gives the operating system a common interface to hardware services such as interrupts and device I/O. [Nexus-AM source](https://github.com/NJU-ProjectN/nexus-am)
* **Nanos-lite** runs on Nexus-AM and provides program loading, system calls, a simple file system, and task scheduling. [Nanos-lite source](https://github.com/NJU-ProjectN/nanos-lite)
* **Navy-apps** provides the user-space libraries and applications that run on Nanos-lite. [Navy-apps source](https://github.com/NJU-ProjectN/navy-apps)
