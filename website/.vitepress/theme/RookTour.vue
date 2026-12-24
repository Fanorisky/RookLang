<script setup>
import { withBase } from 'vitepress'
import RookCode from './RookCode.vue'
import { sample } from './samples.mjs'

const steps = [
  { id: 'bindings', title: 'Bindings and functions', text: 'Use let for a value that stays put and var for one that changes. Rook infers the type of both. A string can include any expression, as the last line shows.', ...sample('bindings') },
  { id: 'enums', title: 'Enums and matching', text: 'Each variant of an enum can carry its own data. A match takes it apart and must cover every variant.', ...sample('shapes') },
  { id: 'missing', title: 'When a case is missing', text: 'Add a variant and forget to handle it, and the program no longer compiles. The error names the variant.', ...sample('missing'), mark: 'Triangle', error: true },
  { id: 'structs', title: 'Structs and operators', text: 'Structs are values, so assigning one makes a copy. They can define operators such as +.', ...sample('structs') },
  { id: 'classes', title: 'Classes', text: 'Classes are shared by reference and support inheritance. An override has to say so.', ...sample('classes') },
  { id: 'generics', title: 'Generics', text: 'Functions and types can take type parameters. The compiler builds a version for each type you use.', ...sample('generics') },
  { id: 'closures', title: 'Closures', text: 'A function can return another function that remembers the variables around it.', ...sample('closures') },
  { id: 'coroutines', title: 'Coroutines', text: 'A coroutine pauses at each yield and continues when you resume it. Games use them for scripted sequences.', ...sample('coroutines') },
  { id: 'async', title: 'Async and await', text: 'Awaiting a task lets other tasks continue. Processes and HTTP requests work this way.', ...sample('async') },
  { id: 'json', title: 'Errors are values', text: 'Work that can fail returns Ok or Err, and you match on the result. Rook has no null.', ...sample('parse') },
  { id: 'comptime', title: 'Work done at compile time', text: 'A comptime function runs inside the compiler. The finished program contains only the answer.', ...sample('comptime') },
  { id: 'tests', title: 'Tests', text: 'Write tests beside the code they check. Each one runs in its own virtual machine.', ...sample('score', 'test') },
  { id: 'server', title: 'An HTTP server', text: 'The http module answers requests from an ordinary async function. While this runs, open http://127.0.0.1:8080/score to see 42.', ...sample('server'), output: '' }
]
</script>

<template>
  <main>
    <section class="page-hero">
      <div class="wrap">
        <h1>Language tour</h1>
        <p>Thirteen short programs that cover most of Rook. The outputs come from running each program with Rook 2.0.0.</p>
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
        </div>
        <RookCode :title="step.file" :source="step.source" :command="step.command" :output="step.output" :error="step.error" :mark="step.mark" />
      </div>
    </section>
    <section class="band mist">
      <div class="wrap">
        <h2>Go further</h2>
        <p>The <a :href="withBase('/documentation/language.html')">language guide</a> explains the rules behind these examples. The <a :href="withBase('/documentation/advanced.html')">advanced guide</a> adds traits, interfaces, constructors and macros.</p>
      </div>
    </section>
  </main>
</template>
