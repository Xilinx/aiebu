# Introduction
This document outlines the specification of the _ctrlcode_ ISA which serves as the instruction set
interpreted by the *CERT* _VM_ also referred to as _job-runner_ in this document. The _job-runner_
runs on Microblaze uController.
The whole stack is called CERT.

```mermaid
block-beta
  columns 4
  cert_array["CERT Array"]:4
  structcert0["Job-Runner<br/>uController0"]
  structcert1["Job-Runner<br/>uController1"]
  structcert2["..."]
  structcertn["Job-Runner<br/>uControllern"]
  space:4
  space Ctrlcode:2 space
  structcert0 --> Ctrlcode
  structcert1 --> Ctrlcode
  structcert2 --> Ctrlcode
  structcertn --> Ctrlcode
  classDef hdr fill:#e7f1ff,stroke:#084298
  class cert_array hdr
```
*Figure 1: The CERT stack — an array of job-runners interpreting ctrlcode within an application context*

# Control-Code Sequence
The control-code is a sequence of opcodes along with operands, organized as _jobs_ which run in a
pseudo-parallel fashion using cooperative multi-tasking.

Each job is stack-less and has a private set of 8 working registers `r0`..`r7` which can be used as input
and output operands. The sequence of jobs can be followed by user-defined custom data, e.g.
configuration data which is to be transferred via the uC-DMA.

```mermaid
flowchart LR
  begin(( ))
  end_(( ))

  START_JOB(START_JOB)
  START_COND_JOB_PREEMPT(START_COND_JOB_PREEMPT)
  START_JOB_DEFERRED(START_JOB_DEFERRED)
  operations(operations)
  END_JOB(END_JOB)
  EOF(EOF)
  data(data)

  begin --> START_JOB
  START_JOB --> operations
  START_COND_JOB_PREEMPT --> operations
  START_JOB_DEFERRED --> operations
  operations --> operations
  operations --> END_JOB
  END_JOB --> START_JOB
  END_JOB --> START_COND_JOB_PREEMPT
  END_JOB --> START_JOB_DEFERRED
  END_JOB --> EOF
  EOF --> data
  data --> data
  data --> end_
```
*Figure 2: Control-code sequence — jobs followed by optional user-defined custom data*

# Alignment
All operands have to be naturally aligned, i.e. 16-bit numbers may only start on 16-bit boundaries and
32-bit numbers may only start on 32-bit boundaries. The size of an operation, i.e. the opcode followed by all operands,
should be a multiple of 32 bits. To achieve the required alignment, padding operands can be used.

# Endianness
All numbers are encoded in little-endian order.

# Control-Code Pages
Control-code is organized as a series of pages which are paged-in to the shared Data Memory (sDM)
by the uC-DMA in a ping-pong fashion. A page cannot have a barrier or lock dependency on a following page,
although backward dependency should work. Page boundary is hinted by the `.eop` [directive](#directives).

# Control-Code Structure
TODO: Describe START_JOB / END_JOB etc, state diagram?

```mermaid
flowchart TB
  subgraph pages["Page 0 ... Page n"]
    direction TB
    structcert0["Job-0<br/>Opcode 0<br/>Opcode 1<br/>...<br/>Opcode n"]
    structcert1["Job-1<br/>Opcode 0<br/>Opcode 1<br/>...<br/>Opcode n"]
    structcert2["..."]
    structcertn["Job-n<br/>Opcode 0<br/>Opcode 1<br/>...<br/>Opcode n"]
  end
```
*Figure 3: Control code for uC 0 in Column 0 — jobs organized in pages*


# Tile and actor IDs
## Tile
- All DMA S2MM channels
- All DMA MM2S channels

## MEM
- All DMA S2MM channels
- All DMA MM2S channels

## Shim
- All DMA S2MM channels
- All DMA MM2S channels

# Binary Format
Control-code asm files are assembled into standard 32-bit ELF binary files. The file is organized into [sections](#directives).
A section's column number and page number tells CERT which column's sDM the section should be loaded on. The page number
is used for cooperative paging using a ping-pong scheme.

```mermaid
block-beta
  columns 1
  elf_header["ELF Header"]
  ctrltext00[".ctrltext.0.0"]
  ctrldata00[".ctrldata.0.0"]
  ctrltext01[".ctrltext.0.1"]
  ctrldata01[".ctrldata.0.1"]
  ctrltext02[".ctrltext.0.2"]
  ctrldata02[".ctrldata.0.2"]
  ctrltext10[".ctrltext.1.0"]
  ctrldata10[".ctrldata.1.0"]
  shstrtab[".shstrtab"]
  dynsym[".dynsym"]
  classDef col0 fill:#cfe2ff,stroke:#084298
  classDef col1 fill:#d1e7dd,stroke:#0f5132
  class ctrltext00,ctrltext01,ctrltext02,ctrldata00,ctrldata01,ctrldata02 col0
  class ctrltext10,ctrldata10 col1
```
*Figure 4: ELF section layout — column 0 with three pages and column 1 with one page*


# Data Types
{% for type in types %}
## {{type.name}}
{{type.description}}
{% endfor %}

# Operations
{% for operation in operations %}
## {{operation.mnemonic}} ({{'0x{:02x}'.format(operation.opcode)}})

{{operation.brief}}

| {{'0x{:02x}'.format(operation.opcode)}} | - |{% for arg in operation.arguments %} {{get_arg_name(arg)}} |{% endfor %} instruction size |
| :-: | - |{% for arg in operation.arguments %} - |{% endfor %} -: |
| opcode (8b) | pad (8b) |{% for arg in operation.arguments %} {{arg.type}} ({{get_arg_width(arg)}}b) |{% endfor %} {{get_operation_size(operation)}}B |

{{operation.description}}
{% endfor %}

# Directives
The directive syntax is same as that used by GNU assembler <https://sourceware.org/binutils/docs/as/Pseudo-Ops.html>,
although only the following subset is supported.

{% for directive in directives %}
## {{directive.mnemonic}}

{{directive.brief}}

|`{{directive.mnemonic}}` |{% for arg in directive.arguments %} {{arg.name}} |{% endfor %}
|-|{% for arg in directive.arguments %} - |{% endfor %}
|-|{% for arg in directive.arguments %} {{arg.type}} |{% endfor %}

{{directive.description}}
{% endfor %}
