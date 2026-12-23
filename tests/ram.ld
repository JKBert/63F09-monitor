/* a program in the internal RAM */
SECTIONS
{
  . = 0xFFFC1000;
  .text : { *(.text) }
}
