<script setup>
import { withBase } from 'vitepress'
import RookCode from './RookCode.vue'
import { release } from './release.mjs'
import { examples, sample } from './samples.mjs'

const playable = new Set(examples.map((item) => item.name))

const steps = [
  { id: 'bindings', title: 'Bindings and functions', text: 'Use let for a value that stays put and var for one that changes. Rook infers the type of both. A string can include any expression, as the last line shows.', ...sample('bindings') },
  { id: 'enums', title: 'Enums and matching', text: 'Each variant of an enum can carry its own data. A match takes it apart and must cover every variant.', ...sample('shapes') },
  { id: 'missing', title: 'When a case is missing', text: 'Add a variant and forget to handle it, and the program no longer compiles. The error names the variant.', ...sample('overdue'), mark: 'Overdue', error: true },
  { id: 'structs', title: 'Structs and operators', text: 'Structs are values, so assigning one makes a copy. They can define operators such as +.', ...sample('structs') },
  { id: 'classes', title: 'Classes', text: 'Classes are shared by reference and support inheritance. An override has to say so.', ...sample('classes') },
  { id: 'generics', title: 'Generics', text: 'Here map turns a Box<Int> into a Box<String>. Rook catches a missing return even in an unused method. It checks operations that depend on T and U when a call supplies those types.', ...sample('generics') },
  { id: 'closures', title: 'Closures', text: 'A function can return another function that remembers the variables around it.', ...sample('closures') },
  { id: 'coroutines', title: 'Coroutines', text: 'A coroutine pauses at each yield and continues when it is resumed. A for loop can read its values one at a time.', ...sample('coroutines') },
  { id: 'async', title: 'Async and await', text: 'A task gives way to others at each yield or await. Here two tasks take turns. Processes and HTTP requests work this way too.', ...sample('async') },
  { id: 'errors', title: 'Errors are values', text: 'Work that can fail returns Ok or Err, and you match on the result. Rook has no null.', ...sample('config') },
  { id: 'comptime', title: 'Work done at compile time', text: 'A comptime function runs inside the compiler. The finished program contains only the answer.', ...sample('comptime') },
  { id: 'tests', title: 'Tests', text: 'Write tests beside the code they check. Each one runs in its own virtual machine.', ...sample('discount', 'test') },
  { id: 'server', title: 'An HTTP server', text: 'The http module answers requests from an ordinary async method. The output below comes from curl in a second terminal.', ...sample('notes'), command: 'curl -d "Call Rani" localhost:8080/notes' }
]
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="wrap">
        <h1>Language tour</h1>
        <p>Thirteen short programs that cover most of Rook. The outputs come from running each program with {{ release.label }}.</p>
        <nav class="jump" aria-label="Tour sections">
          <a v-for="step in steps" :key="step.id" :href="'#' + step.id">{{ step.title }}</a>
        </nav>
      </div>
    </section>
    <section v-for="step in steps" :id="step.id" :key="step.id" class="tour-step">
      <div class="wrap split">
        <div class="tour-text">
          <h2>{{ step.title }}</h2>
          <p>{{ step.text }}</p>
          <p v-if="playable.has(step.name)"><a :href="withBase('/playground.html#' + step.name)">Open in the playground</a></p>
        </div>
        <RookCode :title="step.file" :source="step.source" :command="step.command" :output="step.output" :error="step.error" :mark="step.mark" />
      </div>
    </section>
    <section class="band mist">
      <div class="wrap">
        <h2>Go further</h2>
        <p>The <a :href="withBase('/documentation/language.html')">language guide</a> explains the rules behind these examples. The <a :href="withBase('/documentation/advanced.html')">advanced guide</a> adds traits, interfaces and constructors. Libraries can also write code for you, as <a :href="withBase('/documentation/generators.html')">macros and generated code</a> shows.</p>
      </div>
    </section>
  </main>
</template>
